#![no_std]
use core::panic::PanicInfo;

mod network;
mod tls;
mod ps2_keyboard;
mod ps2_mouse;
#[cfg(target_arch = "x86_64")]
mod rtl8139;
#[cfg(target_arch = "x86_64")]
mod usb_net;
#[cfg(not(target_arch = "x86_64"))]
mod rtl8139 {
    #[no_mangle]
    pub extern "C" fn rtl8139_init() -> bool {
        false
    }

    #[no_mangle]
    pub extern "C" fn rtl8139_is_ready() -> bool {
        false
    }

    #[no_mangle]
    pub extern "C" fn rtl8139_get_mac(_output: *mut u8) -> bool {
        false
    }

    #[no_mangle]
    pub extern "C" fn rtl8139_send(_frame: *const u8, _length: usize) -> bool {
        false
    }

    #[no_mangle]
    pub extern "C" fn rtl8139_receive(_output: *mut u8, _capacity: usize) -> usize {
        0
    }
}
#[cfg(not(target_arch = "x86_64"))]
mod usb_net {
    #[no_mangle]
    pub extern "C" fn usb_net_init() -> bool {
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
}
mod virtio_gpu;

#[no_mangle]
pub extern "C" fn rust_test() -> u64 {
    0xDEADBEEF
}

extern "C" {
    fn kernel_panic(message: *const core::ffi::c_char, code: u16) -> !;
}
#[panic_handler]
fn panic(_info: &PanicInfo) -> ! {
    unsafe {
        kernel_panic(_info.message().as_str().unwrap().as_ptr().cast::<i8>(), 0x2);
    }
}
