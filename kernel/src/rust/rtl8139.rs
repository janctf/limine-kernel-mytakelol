use core::ptr;

const PCI_ADDRESS: u16 = 0xCF8;
const PCI_DATA: u16 = 0xCFC;
const RTL8139_VENDOR: u16 = 0x10EC;
const RTL8139_DEVICE: u16 = 0x8139;
const RX_RING_SIZE: usize = 8192;
const RX_BUFFER_SIZE: usize = RX_RING_SIZE + 16 + 2048;
const TX_BUFFER_SIZE: usize = 1536;
const MAX_FRAME_SIZE: usize = 1514;
const PAGE_SIZE: u64 = 4096;
const RESET_TIMEOUT: usize = 100_000;

extern "C" {
    fn pmm_alloc_contiguous_pages(page_count: u64) -> u64;
    fn pmm_free_page(address: u64);
    fn kernel_hhdm_offset() -> u64;
}

static mut IO_BASE: u16 = 0;
static mut RX_BUFFER: *mut u8 = ptr::null_mut();
static mut RX_OFFSET: usize = 0;
static mut TX_PHYSICAL: u64 = 0;
static mut TX_BUFFER: *mut u8 = ptr::null_mut();
static mut TX_INDEX: usize = 0;
static mut ACTIVE: bool = false;

#[inline]
unsafe fn outb(port: u16, value: u8) {
    core::arch::asm!(
        "out dx, al",
        in("dx") port,
        in("al") value,
        options(nomem, nostack, preserves_flags)
    );
}

#[inline]
unsafe fn outw(port: u16, value: u16) {
    core::arch::asm!(
        "out dx, ax",
        in("dx") port,
        in("ax") value,
        options(nomem, nostack, preserves_flags)
    );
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
unsafe fn inb(port: u16) -> u8 {
    let value: u8;
    core::arch::asm!(
        "in al, dx",
        in("dx") port,
        out("al") value,
        options(nomem, nostack, preserves_flags)
    );
    value
}

#[inline]
unsafe fn inw(port: u16) -> u16 {
    let value: u16;
    core::arch::asm!(
        "in ax, dx",
        in("dx") port,
        out("ax") value,
        options(nomem, nostack, preserves_flags)
    );
    value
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

fn pci_address(device: u8, offset: u8) -> u32 {
    0x8000_0000 | ((device as u32) << 11) | ((offset as u32) & 0xFC)
}

unsafe fn pci_read_u16(device: u8, offset: u8) -> u16 {
    outl(PCI_ADDRESS, pci_address(device, offset));
    inw(PCI_DATA + (offset as u16 & 2))
}

unsafe fn pci_write_u16(device: u8, offset: u8, value: u16) {
    outl(PCI_ADDRESS, pci_address(device, offset));
    outw(PCI_DATA + (offset as u16 & 2), value);
}

unsafe fn release_pages(physical: u64, pages: u64) {
    if physical != 0 {
        for page in 0..pages {
            pmm_free_page(physical + page * PAGE_SIZE);
        }
    }
}

unsafe fn dma_address(physical: u64) -> *mut u8 {
    match physical.checked_add(kernel_hhdm_offset()) {
        Some(address) => address as *mut u8,
        None => ptr::null_mut(),
    }
}

unsafe fn find_device() -> Option<(u8, u16)> {
    for device in 0..32 {
        if pci_read_u16(device, 0) == RTL8139_VENDOR && pci_read_u16(device, 2) == RTL8139_DEVICE {
            outl(PCI_ADDRESS, pci_address(device, 0x10));
            let bar = inl(PCI_DATA);
            if bar & 1 != 0 {
                let io_base = (bar & 0xFFFC) as u16;
                if io_base != 0 && io_base <= u16::MAX - 0x54 {
                    return Some((device, io_base));
                }
            }
        }
    }
    None
}

unsafe fn initialize() -> bool {
    if ACTIVE {
        return true;
    }
    let (device, io_base) = match find_device() {
        Some(device) => device,
        None => return false,
    };

    let command = pci_read_u16(device, 0x04) | 0x0005;
    pci_write_u16(device, 0x04, command);

    let rx_physical = pmm_alloc_contiguous_pages(3);
    if rx_physical == 0 || rx_physical > u32::MAX as u64 - (3 * PAGE_SIZE - 1) {
        release_pages(rx_physical, 3);
        return false;
    }
    let rx_buffer = dma_address(rx_physical);
    if rx_buffer.is_null() {
        release_pages(rx_physical, 3);
        return false;
    }

    let tx_physical = pmm_alloc_contiguous_pages(2);
    if tx_physical == 0 || tx_physical > u32::MAX as u64 - (2 * PAGE_SIZE - 1) {
        release_pages(tx_physical, 2);
        release_pages(rx_physical, 3);
        return false;
    }
    let tx_buffer = dma_address(tx_physical);
    if tx_buffer.is_null() {
        release_pages(tx_physical, 2);
        release_pages(rx_physical, 3);
        return false;
    }

    ptr::write_bytes(rx_buffer, 0, RX_BUFFER_SIZE);
    ptr::write_bytes(tx_buffer, 0, 2 * PAGE_SIZE as usize);
    IO_BASE = io_base;
    RX_BUFFER = rx_buffer;
    RX_OFFSET = 0;
    TX_PHYSICAL = tx_physical;
    TX_BUFFER = tx_buffer;
    TX_INDEX = 0;

    outb(io_base + 0x52, 0);
    outb(io_base + 0x37, 0x10);
    let mut reset = false;
    for _ in 0..RESET_TIMEOUT {
        if inb(io_base + 0x37) & 0x10 == 0 {
            reset = true;
            break;
        }
        core::hint::spin_loop();
    }
    if !reset {
        release_pages(tx_physical, 2);
        release_pages(rx_physical, 3);
        IO_BASE = 0;
        RX_BUFFER = ptr::null_mut();
        TX_PHYSICAL = 0;
        TX_BUFFER = ptr::null_mut();
        return false;
    }

    outl(io_base + 0x30, rx_physical as u32);
    outb(io_base + 0x3C, 0);
    outw(io_base + 0x3A, 0);
    outb(io_base + 0x37, 0x0C);
    outl(io_base + 0x44, 0x0000_008F);
    outl(io_base + 0x40, 0x0300_0700);
    outw(io_base + 0x38, 0xFFF0);
    ACTIVE = true;
    true
}

#[no_mangle]
pub extern "C" fn rtl8139_init() -> bool {
    unsafe { initialize() }
}

#[no_mangle]
pub extern "C" fn rtl8139_is_ready() -> bool {
    unsafe { ACTIVE }
}

#[no_mangle]
pub extern "C" fn rtl8139_get_mac(output: *mut u8) -> bool {
    if output.is_null() {
        return false;
    }
    unsafe {
        if !ACTIVE {
            return false;
        }
        for index in 0..6 {
            output
                .add(index)
                .write_volatile(inb(IO_BASE + index as u16));
        }
    }
    true
}

#[no_mangle]
pub extern "C" fn rtl8139_send(frame: *const u8, length: usize) -> bool {
    if frame.is_null() || !(14..=MAX_FRAME_SIZE).contains(&length) {
        return false;
    }
    unsafe {
        if !ACTIVE {
            return false;
        }
        let index = TX_INDEX;
        let status_port = IO_BASE + 0x10 + (index as u16 * 4);
        let mut available = false;
        for _ in 0..RESET_TIMEOUT {
            if inl(status_port) & 0x2000 != 0 {
                available = true;
                break;
            }
            core::hint::spin_loop();
        }
        if !available {
            return false;
        }

        let buffer = TX_BUFFER.add(index * TX_BUFFER_SIZE);
        ptr::copy_nonoverlapping(frame, buffer, length);
        let transmit_length = length.max(60);
        if transmit_length > length {
            ptr::write_bytes(buffer.add(length), 0, transmit_length - length);
        }
        outl(
            IO_BASE + 0x20 + index as u16 * 4,
            (TX_PHYSICAL + (index * TX_BUFFER_SIZE) as u64) as u32,
        );
        outl(status_port, transmit_length as u32);
        TX_INDEX = (index + 1) & 3;
        true
    }
}

#[no_mangle]
pub extern "C" fn rtl8139_receive(output: *mut u8, capacity: usize) -> usize {
    if output.is_null() || capacity == 0 {
        return 0;
    }
    unsafe {
        if !ACTIVE || inb(IO_BASE + 0x37) & 1 != 0 {
            return 0;
        }

        let header = RX_BUFFER.add(RX_OFFSET);
        let status = ptr::read_volatile(header as *const u16);
        let length = ptr::read_volatile(header.add(2) as *const u16) as usize;
        if !(4..=2048).contains(&length) {
            RX_OFFSET = 0;
            outw(IO_BASE + 0x38, 0xFFF0);
            return 0;
        }

        let payload_length = length - 4;
        let next_offset = (RX_OFFSET + 4 + length + 3) & !3;
        RX_OFFSET = next_offset % RX_RING_SIZE;
        outw(IO_BASE + 0x38, RX_OFFSET.wrapping_sub(16) as u16);

        if status & 1 == 0 || payload_length > capacity {
            return 0;
        }
        ptr::copy_nonoverlapping(header.add(4), output, payload_length);
        payload_length
    }
}
