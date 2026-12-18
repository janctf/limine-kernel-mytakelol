use core::mem::size_of;
use core::ptr;
use core::sync::atomic::{fence, Ordering};

const PCI_CONFIG_ADDRESS: u16 = 0xCF8;
const PCI_CONFIG_DATA: u16 = 0xCFC;
const VIRTIO_VENDOR_ID: u16 = 0x1AF4;
const VIRTIO_GPU_LEGACY_DEVICE_ID: u16 = 0x1010;
const VIRTIO_GPU_DEVICE_ID: u16 = 0x1050;
const PAGE_SIZE: u64 = 4096;
const RESOURCE_ID: u32 = 1;
const GPU_FORMAT_B8G8R8X8_UNORM: u32 = 2;
const RESP_OK_NODATA: u32 = 0x1100;
const CMD_RESOURCE_CREATE_2D: u32 = 0x0101;
const CMD_SET_SCANOUT: u32 = 0x0103;
const CMD_RESOURCE_FLUSH: u32 = 0x0104;
const CMD_TRANSFER_TO_HOST_2D: u32 = 0x0105;
const CMD_RESOURCE_ATTACH_BACKING: u32 = 0x0106;
const MAX_QUEUE_WAIT: usize = 20_000_000;

#[repr(C)]
#[derive(Clone, Copy)]
struct VirtQueueDescriptor {
    address: u64,
    length: u32,
    flags: u16,
    next: u16,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct VirtioGpuHeader {
    command_type: u32,
    flags: u32,
    fence_id: u64,
    context_id: u32,
    padding: [u32; 3],
}

#[repr(C)]
#[derive(Clone, Copy)]
struct VirtioGpuRect {
    x: u32,
    y: u32,
    width: u32,
    height: u32,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct ResourceCreate2d {
    header: VirtioGpuHeader,
    resource_id: u32,
    format: u32,
    width: u32,
    height: u32,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct ResourceAttachBacking {
    header: VirtioGpuHeader,
    resource_id: u32,
    entry_count: u32,
    address: u64,
    length: u32,
    padding: u32,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct SetScanout {
    header: VirtioGpuHeader,
    rectangle: VirtioGpuRect,
    scanout_id: u32,
    resource_id: u32,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct TransferToHost2d {
    header: VirtioGpuHeader,
    rectangle: VirtioGpuRect,
    offset: u64,
    resource_id: u32,
    padding: u32,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct ResourceFlush {
    header: VirtioGpuHeader,
    rectangle: VirtioGpuRect,
    resource_id: u32,
    padding: u32,
}

extern "C" {
    fn pmm_alloc_contiguous_pages(page_count: u64) -> u64;
    fn pmm_free_page(address: u64);
    fn kernel_hhdm_offset() -> u64;
}

static mut IO_BASE: u16 = 0;
static mut QUEUE_SIZE: u16 = 0;
static mut QUEUE_VIRTUAL: *mut u8 = ptr::null_mut();
static mut COMMAND_VIRTUAL: *mut u8 = ptr::null_mut();
static mut COMMAND_PHYSICAL: u64 = 0;
static mut FRAMEBUFFER_VIRTUAL: *mut u32 = ptr::null_mut();
static mut FRAMEBUFFER_WIDTH: u32 = 0;
static mut FRAMEBUFFER_HEIGHT: u32 = 0;
static mut FRAMEBUFFER_BYTES: u32 = 0;
static mut AVAIL_OFFSET: usize = 0;
static mut USED_OFFSET: usize = 0;
static mut LAST_USED_INDEX: u16 = 0;
static mut GPU_ACTIVE: bool = false;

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

fn pci_address(bus: u8, device: u8, function: u8, offset: u8) -> u32 {
    0x8000_0000
        | ((bus as u32) << 16)
        | ((device as u32) << 11)
        | ((function as u32) << 8)
        | ((offset as u32) & 0xFC)
}

unsafe fn pci_read_u32(bus: u8, device: u8, function: u8, offset: u8) -> u32 {
    outl(
        PCI_CONFIG_ADDRESS,
        pci_address(bus, device, function, offset),
    );
    inl(PCI_CONFIG_DATA)
}

unsafe fn pci_read_u16(bus: u8, device: u8, function: u8, offset: u8) -> u16 {
    outl(
        PCI_CONFIG_ADDRESS,
        pci_address(bus, device, function, offset),
    );
    inw(PCI_CONFIG_DATA + (offset as u16 & 2))
}

unsafe fn pci_read_u8(bus: u8, device: u8, function: u8, offset: u8) -> u8 {
    outl(
        PCI_CONFIG_ADDRESS,
        pci_address(bus, device, function, offset),
    );
    inb(PCI_CONFIG_DATA + (offset as u16 & 3))
}

unsafe fn pci_write_u16(bus: u8, device: u8, function: u8, offset: u8, value: u16) {
    outl(
        PCI_CONFIG_ADDRESS,
        pci_address(bus, device, function, offset),
    );
    outw(PCI_CONFIG_DATA + (offset as u16 & 2), value);
}

unsafe fn find_gpu() -> Option<(u8, u8, u8)> {
    for device in 0..32 {
        let vendor = pci_read_u16(0, device, 0, 0);
        if vendor == u16::MAX {
            continue;
        }
        let header_type = pci_read_u8(0, device, 0, 0x0E);
        let functions = if header_type & 0x80 != 0 { 8 } else { 1 };
        for function in 0..functions {
            let vendor = pci_read_u16(0, device, function, 0);
            let device_id = pci_read_u16(0, device, function, 2);
            if vendor == VIRTIO_VENDOR_ID
                && (device_id == VIRTIO_GPU_LEGACY_DEVICE_ID
                    || device_id == VIRTIO_GPU_DEVICE_ID)
            {
                return Some((0, device, function));
            }
        }
    }
    None
}

unsafe fn dma_virtual_address(physical: u64) -> *mut u8 {
    let offset = kernel_hhdm_offset();
    match physical.checked_add(offset) {
        Some(address) => address as *mut u8,
        None => ptr::null_mut(),
    }
}

unsafe fn release_pages(physical: u64, page_count: u64) {
    if physical == 0 {
        return;
    }
    for page in 0..page_count {
        pmm_free_page(physical + page * PAGE_SIZE);
    }
}

unsafe fn align_up(value: usize, alignment: usize) -> Option<usize> {
    value
        .checked_add(alignment - 1)
        .map(|value| value & !(alignment - 1))
}

unsafe fn set_device_status(status: u8) {
    outb(IO_BASE + 0x12, status);
}

unsafe fn submit_command(request: *const u8, request_length: usize) -> bool {
    if !GPU_ACTIVE
        || request.is_null()
        || request_length == 0
        || request_length > PAGE_SIZE as usize
    {
        return false;
    }

    let queue_size = QUEUE_SIZE as usize;
    let descriptor_table = QUEUE_VIRTUAL as *mut VirtQueueDescriptor;
    let request_buffer = COMMAND_VIRTUAL;
    let response_buffer = COMMAND_VIRTUAL.add(PAGE_SIZE as usize);
    ptr::copy_nonoverlapping(request, request_buffer, request_length);
    ptr::write_bytes(response_buffer, 0, PAGE_SIZE as usize);

    ptr::write_volatile(
        descriptor_table,
        VirtQueueDescriptor {
            address: COMMAND_PHYSICAL,
            length: request_length as u32,
            flags: 1,
            next: 1,
        },
    );
    ptr::write_volatile(
        descriptor_table.add(1),
        VirtQueueDescriptor {
            address: COMMAND_PHYSICAL + PAGE_SIZE,
            length: 24,
            flags: 2,
            next: 0,
        },
    );

    let available = QUEUE_VIRTUAL.add(AVAIL_OFFSET);
    let available_index = available.add(2) as *mut u16;
    let current_index = ptr::read_volatile(available_index);
    let ring_entry = available.add(4 + (current_index as usize % queue_size) * 2) as *mut u16;
    ptr::write_volatile(ring_entry, 0);
    fence(Ordering::Release);
    ptr::write_volatile(available_index, current_index.wrapping_add(1));
    outw(IO_BASE + 0x10, 0);

    let used = QUEUE_VIRTUAL.add(USED_OFFSET);
    let used_index = used.add(2) as *mut u16;
    for _ in 0..MAX_QUEUE_WAIT {
        let completed_index = ptr::read_volatile(used_index);
        if completed_index != LAST_USED_INDEX {
            fence(Ordering::Acquire);
            let element =
                used.add(4 + (LAST_USED_INDEX as usize % queue_size) * 8);
            let descriptor_id = ptr::read_volatile(element as *const u32);
            LAST_USED_INDEX = LAST_USED_INDEX.wrapping_add(1);
            return descriptor_id == 0
                && ptr::read_volatile(response_buffer as *const u32) == RESP_OK_NODATA;
        }
        core::hint::spin_loop();
    }
    false
}

unsafe fn submit_struct<T>(request: &T) -> bool {
    submit_command(request as *const T as *const u8, size_of::<T>())
}

fn gpu_header(command_type: u32) -> VirtioGpuHeader {
    VirtioGpuHeader {
        command_type,
        flags: 0,
        fence_id: 0,
        context_id: 0,
        padding: [0; 3],
    }
}

unsafe fn transfer_framebuffer() -> bool {
    let rectangle = VirtioGpuRect {
        x: 0,
        y: 0,
        width: FRAMEBUFFER_WIDTH,
        height: FRAMEBUFFER_HEIGHT,
    };
    let transfer = TransferToHost2d {
        header: gpu_header(CMD_TRANSFER_TO_HOST_2D),
        rectangle,
        offset: 0,
        resource_id: RESOURCE_ID,
        padding: 0,
    };
    if !submit_struct(&transfer) {
        return false;
    }
    let flush = ResourceFlush {
        header: gpu_header(CMD_RESOURCE_FLUSH),
        rectangle,
        resource_id: RESOURCE_ID,
        padding: 0,
    };
    submit_struct(&flush)
}

unsafe fn initialize_gpu(
    source: u64,
    width: u32,
    height: u32,
    source_pitch: u32,
) -> u64 {
    if source == 0
        || width == 0
        || height == 0
        || width > 4096
        || height > 2160
        || source_pitch < width.saturating_mul(4)
        || source_pitch & 3 != 0
    {
        return 0;
    }
    let framebuffer_bytes = match (width as u64)
        .checked_mul(height as u64)
        .and_then(|pixels| pixels.checked_mul(4))
    {
        Some(bytes) if bytes <= u32::MAX as u64 => bytes,
        _ => return 0,
    };
    let framebuffer_pages = (framebuffer_bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    let framebuffer_physical = pmm_alloc_contiguous_pages(framebuffer_pages);
    if framebuffer_physical == 0 {
        return 0;
    }
    let framebuffer = dma_virtual_address(framebuffer_physical) as *mut u32;
    if framebuffer.is_null() {
        release_pages(framebuffer_physical, framebuffer_pages);
        return 0;
    }
    let source_pixels = source as *const u32;
    let source_stride = (source_pitch / 4) as usize;
    for y in 0..height as usize {
        ptr::copy_nonoverlapping(
            source_pixels.add(y * source_stride),
            framebuffer.add(y * width as usize),
            width as usize,
        );
    }

    let pci_device = match find_gpu() {
        Some(device) => device,
        None => {
            release_pages(framebuffer_physical, framebuffer_pages);
            return 0;
        }
    };
    let (bus, device, function) = pci_device;
    let mut pci_command = pci_read_u16(bus, device, function, 0x04);
    pci_command |= 0x0005;
    pci_write_u16(bus, device, function, 0x04, pci_command);
    let bar0 = pci_read_u32(bus, device, function, 0x10);
    if bar0 & 1 == 0 {
        release_pages(framebuffer_physical, framebuffer_pages);
        return 0;
    }
    let io_base = (bar0 & 0xFFFC) as u16;
    if io_base == 0 || io_base > u16::MAX - 0x20 {
        release_pages(framebuffer_physical, framebuffer_pages);
        return 0;
    }
    IO_BASE = io_base;

    set_device_status(0);
    set_device_status(1);
    set_device_status(3);
    let _host_features = inl(IO_BASE);
    outl(IO_BASE + 4, 0);
    outw(IO_BASE + 0x0E, 0);
    let queue_size = inw(IO_BASE + 0x0C);
    if queue_size < 2 || !queue_size.is_power_of_two() {
        set_device_status(0x80);
        release_pages(framebuffer_physical, framebuffer_pages);
        return 0;
    }

    let descriptor_bytes = match (queue_size as usize).checked_mul(16) {
        Some(bytes) => bytes,
        None => {
            set_device_status(0x80);
            release_pages(framebuffer_physical, framebuffer_pages);
            return 0;
        }
    };
    let available_offset = descriptor_bytes;
    let available_size = 6 + queue_size as usize * 2;
    let used_offset = match align_up(available_offset + available_size, PAGE_SIZE as usize) {
        Some(offset) => offset,
        None => {
            set_device_status(0x80);
            release_pages(framebuffer_physical, framebuffer_pages);
            return 0;
        }
    };
    let queue_bytes = match used_offset
        .checked_add(6 + queue_size as usize * 8)
    {
        Some(bytes) => bytes,
        None => {
            set_device_status(0x80);
            release_pages(framebuffer_physical, framebuffer_pages);
            return 0;
        }
    };
    let queue_pages = (queue_bytes as u64 + PAGE_SIZE - 1) / PAGE_SIZE;
    let queue_physical = pmm_alloc_contiguous_pages(queue_pages);
    if queue_physical == 0 || queue_physical >> 12 > u32::MAX as u64 {
        set_device_status(0x80);
        release_pages(queue_physical, queue_pages);
        release_pages(framebuffer_physical, framebuffer_pages);
        return 0;
    }
    let queue_virtual = dma_virtual_address(queue_physical);
    if queue_virtual.is_null() {
        set_device_status(0x80);
        release_pages(queue_physical, queue_pages);
        release_pages(framebuffer_physical, framebuffer_pages);
        return 0;
    }
    ptr::write_bytes(queue_virtual, 0, queue_pages as usize * PAGE_SIZE as usize);
    QUEUE_SIZE = queue_size;
    QUEUE_VIRTUAL = queue_virtual;
    AVAIL_OFFSET = available_offset;
    USED_OFFSET = used_offset;
    LAST_USED_INDEX = 0;
    outl(IO_BASE + 8, (queue_physical >> 12) as u32);

    let command_physical = pmm_alloc_contiguous_pages(2);
    if command_physical == 0 {
        set_device_status(0x80);
        release_pages(queue_physical, queue_pages);
        release_pages(framebuffer_physical, framebuffer_pages);
        QUEUE_VIRTUAL = ptr::null_mut();
        return 0;
    }
    let command_virtual = dma_virtual_address(command_physical);
    if command_virtual.is_null() {
        set_device_status(0x80);
        release_pages(command_physical, 2);
        release_pages(queue_physical, queue_pages);
        release_pages(framebuffer_physical, framebuffer_pages);
        QUEUE_VIRTUAL = ptr::null_mut();
        return 0;
    }
    ptr::write_bytes(command_virtual, 0, 2 * PAGE_SIZE as usize);
    COMMAND_VIRTUAL = command_virtual;
    COMMAND_PHYSICAL = command_physical;
    FRAMEBUFFER_VIRTUAL = framebuffer;
    FRAMEBUFFER_WIDTH = width;
    FRAMEBUFFER_HEIGHT = height;
    FRAMEBUFFER_BYTES = framebuffer_bytes as u32;

    set_device_status(7);
    GPU_ACTIVE = true;

    let create = ResourceCreate2d {
        header: gpu_header(CMD_RESOURCE_CREATE_2D),
        resource_id: RESOURCE_ID,
        format: GPU_FORMAT_B8G8R8X8_UNORM,
        width,
        height,
    };
    let attach = ResourceAttachBacking {
        header: gpu_header(CMD_RESOURCE_ATTACH_BACKING),
        resource_id: RESOURCE_ID,
        entry_count: 1,
        address: framebuffer_physical,
        length: FRAMEBUFFER_BYTES,
        padding: 0,
    };
    let scanout = SetScanout {
        header: gpu_header(CMD_SET_SCANOUT),
        rectangle: VirtioGpuRect {
            x: 0,
            y: 0,
            width,
            height,
        },
        scanout_id: 0,
        resource_id: RESOURCE_ID,
    };
    if !submit_struct(&create) || !submit_struct(&attach) || !submit_struct(&scanout)
        || !transfer_framebuffer()
    {
        GPU_ACTIVE = false;
        set_device_status(0x80);
        release_pages(command_physical, 2);
        release_pages(queue_physical, queue_pages);
        release_pages(framebuffer_physical, framebuffer_pages);
        IO_BASE = 0;
        QUEUE_SIZE = 0;
        QUEUE_VIRTUAL = ptr::null_mut();
        COMMAND_VIRTUAL = ptr::null_mut();
        COMMAND_PHYSICAL = 0;
        FRAMEBUFFER_VIRTUAL = ptr::null_mut();
        FRAMEBUFFER_WIDTH = 0;
        FRAMEBUFFER_HEIGHT = 0;
        FRAMEBUFFER_BYTES = 0;
        return 0;
    }

    framebuffer as u64
}

#[no_mangle]
pub extern "C" fn virtio_gpu_init(
    source: u64,
    width: u32,
    height: u32,
    source_pitch: u32,
) -> u64 {
    unsafe { initialize_gpu(source, width, height, source_pitch) }
}

#[no_mangle]
pub extern "C" fn virtio_gpu_present() -> bool {
    unsafe { GPU_ACTIVE && transfer_framebuffer() }
}
