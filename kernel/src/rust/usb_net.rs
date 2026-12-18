use core::ptr;
use core::sync::atomic::{AtomicBool, Ordering};

const PCI_CONFIG_ADDRESS: u16 = 0x0CF8;
const PCI_CONFIG_DATA: u16 = 0x0CFC;
const PCI_CLASS_XHCI: u32 = 0x0C03_30;
const PCI_COMMAND_MEMORY: u16 = 1 << 1;
const XHCI_MAX_PORTS: usize = 255;
const XHCI_CAP_LENGTH_MIN: usize = 0x20;
const XHCI_PORTS_OFFSET: usize = 0x400;
const XHCI_PORT_STRIDE: usize = 0x10;
const PORTSC_CONNECTED: u32 = 1;

extern "C" {
    fn kernel_hhdm_offset() -> u64;
}

static LOCKED: AtomicBool = AtomicBool::new(false);
static mut HOST_FOUND: bool = false;
static mut CONNECTED_PORTS: u8 = 0;
static mut HOST_VERSION: u16 = 0;

struct LockGuard;

impl LockGuard {
    fn acquire() -> Self {
        while LOCKED
            .compare_exchange_weak(false, true, Ordering::Acquire, Ordering::Relaxed)
            .is_err()
        {
            core::hint::spin_loop();
        }
        Self
    }
}

impl Drop for LockGuard {
    fn drop(&mut self) {
        LOCKED.store(false, Ordering::Release);
    }
}

#[inline]
unsafe fn outl(port: u16, value: u32) {
    core::arch::asm!(
        "out dx, eax",
        in("dx") port,
        in("eax") value,
        options(nomem, nostack, preserves_flags)
    );
}

#[inline]
unsafe fn inl(port: u16) -> u32 {
    let value: u32;
    core::arch::asm!(
        "in eax, dx",
        in("dx") port,
        out("eax") value,
        options(nomem, nostack, preserves_flags)
    );
    value
}

fn pci_config_address(bus: u16, device: u8, function: u8, offset: u8) -> u32 {
    0x8000_0000
        | ((bus as u32) << 16)
        | ((device as u32) << 11)
        | ((function as u32) << 8)
        | ((offset as u32) & 0xFC)
}

unsafe fn pci_read_u32(bus: u16, device: u8, function: u8, offset: u8) -> u32 {
    outl(
        PCI_CONFIG_ADDRESS,
        pci_config_address(bus, device, function, offset),
    );
    inl(PCI_CONFIG_DATA)
}

unsafe fn pci_write_u16(bus: u16, device: u8, function: u8, offset: u8, value: u16) {
    outl(
        PCI_CONFIG_ADDRESS,
        pci_config_address(bus, device, function, offset),
    );
    core::arch::asm!(
        "out dx, ax",
        in("dx") PCI_CONFIG_DATA + (offset as u16 & 2),
        in("ax") value,
        options(nomem, nostack, preserves_flags)
    );
}

unsafe fn xhci_mmio_base(bus: u16, device: u8, function: u8) -> Option<u64> {
    let bar_low = pci_read_u32(bus, device, function, 0x10);
    if bar_low & 1 != 0 {
        return None;
    }

    let bar_type = (bar_low >> 1) & 3;
    let physical = if bar_type == 2 {
        let bar_high = pci_read_u32(bus, device, function, 0x14);
        ((bar_high as u64) << 32) | ((bar_low & !0xF) as u64)
    } else if bar_type == 0 {
        (bar_low & !0xF) as u64
    } else {
        return None;
    };
    if physical == 0 {
        return None;
    }

    let command = pci_read_u32(bus, device, function, 0x04) as u16;
    if command & PCI_COMMAND_MEMORY == 0 {
        pci_write_u16(
            bus,
            device,
            function,
            0x04,
            command | PCI_COMMAND_MEMORY,
        );
    }

    physical.checked_add(kernel_hhdm_offset())
}

unsafe fn inspect_xhci(base: u64) -> Option<(u16, u8)> {
    if base == 0 || base & 0x3 != 0 {
        return None;
    }
    let registers = base as *const u8;
    let cap_length = ptr::read_volatile(registers) as usize;
    if cap_length < XHCI_CAP_LENGTH_MIN {
        return None;
    }

    let version = ptr::read_volatile(registers.add(2) as *const u16);
    if version == 0 || version == u16::MAX {
        return None;
    }
    let structural = ptr::read_volatile(registers.add(4) as *const u32);
    let max_ports = (structural >> 24) as usize;
    if max_ports == 0 || max_ports > XHCI_MAX_PORTS {
        return None;
    }

    let operational = registers.add(cap_length);
    let ports = operational.add(XHCI_PORTS_OFFSET);
    let mut connected = 0u8;
    for index in 0..max_ports {
        let offset = index.checked_mul(XHCI_PORT_STRIDE)?;
        let port_status = ptr::read_volatile(ports.add(offset) as *const u32);
        if port_status & PORTSC_CONNECTED != 0 {
            connected = connected.saturating_add(1);
        }
    }

    Some((version, connected))
}

unsafe fn discover_xhci() -> Option<(u16, u8)> {
    for bus in 0u16..=255 {
        for device in 0u8..32 {
            let function_zero = pci_read_u32(bus, device, 0, 0);
            if function_zero as u16 == u16::MAX {
                continue;
            }

            let header = pci_read_u32(bus, device, 0, 0x0C);
            let function_count = if (header >> 23) & 1 != 0 { 8 } else { 1 };
            for function in 0u8..function_count {
                let identity = if function == 0 {
                    function_zero
                } else {
                    pci_read_u32(bus, device, function, 0)
                };
                if identity as u16 == u16::MAX {
                    continue;
                }

                let class = pci_read_u32(bus, device, function, 0x08) >> 8;
                if class != PCI_CLASS_XHCI {
                    continue;
                }

                if let Some(base) = xhci_mmio_base(bus, device, function) {
                    if let Some(status) = inspect_xhci(base) {
                        return Some(status);
                    }
                }
            }
        }
    }
    None
}

#[no_mangle]
pub extern "C" fn usb_net_init() -> bool {
    let _guard = LockGuard::acquire();
    unsafe {
        HOST_FOUND = false;
        CONNECTED_PORTS = 0;
        HOST_VERSION = 0;
        if let Some((version, connected)) = discover_xhci() {
            HOST_FOUND = true;
            CONNECTED_PORTS = connected;
            HOST_VERSION = version;
        }
    }

    // Enumeration and USB Ethernet class transports are not implemented yet.
    false
}

#[no_mangle]
pub extern "C" fn usb_net_is_ready() -> bool {
    false
}

#[no_mangle]
pub extern "C" fn usb_net_get_mac(_output: *mut u8) -> bool {
    false
}

#[no_mangle]
pub extern "C" fn usb_net_send(_frame: *const u8, _length: usize) -> bool {
    false
}

#[no_mangle]
pub extern "C" fn usb_net_receive(_output: *mut u8, _capacity: usize) -> usize {
    0
}

#[no_mangle]
pub extern "C" fn usb_xhci_host_found() -> bool {
    let _guard = LockGuard::acquire();
    unsafe { HOST_FOUND }
}

#[no_mangle]
pub extern "C" fn usb_xhci_connected_ports() -> u8 {
    let _guard = LockGuard::acquire();
    unsafe { CONNECTED_PORTS }
}

#[no_mangle]
pub extern "C" fn usb_xhci_version() -> u16 {
    let _guard = LockGuard::acquire();
    unsafe { HOST_VERSION }
}
