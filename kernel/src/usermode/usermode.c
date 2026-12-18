#include "usermode.h"
#include "user_syscall.h"
#include "../gdt/gdt.h"
#include "../graphics/graphics.h"
#include "../keyboard/keyboard.h"
#include "../kstd/kstd.h"
#include "../kstd/memory.h"
#include "../mm/pmm.h"
#include "../mm/vmm.h"
#include "../mouse/mouse.h"
#include "../requests/requests.h"
#include "../shell/shell.h"
#include "../rust/network.h"
#include "../terminal/terminal.h"
#include "../devices/tsc/tsc.h"
#include "../timer/timer.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USER_CODE_BASE 0x00400000ULL
#define USER_DOOM_CODE_BASE 0x10000000ULL
#define USER_WAD_BASE 0x20000000ULL
#define USER_STACK_TOP 0x80000000ULL
#define USER_PAGE_SIZE 4096
#define USER_MAX_CODE_PAGES 64
#define USER_DOOM_MAX_CODE_PAGES 512
#define USER_STACK_PAGES 32
#define USER_MAX_COMMAND 128
#define USER_MAX_OUTPUT 1024
#define USER_FRAME_EXIT UINT64_MAX
#define USER_HEAP_BASE 0x90000000ULL
#define USER_HEAP_PAGE_COUNT 8192
#define USER_MAX_ALLOCATIONS 64
#define USER_MAX_ALLOCATION_SIZE (USER_HEAP_PAGE_COUNT * USER_PAGE_SIZE)
#define USER_MAX_WAD_SIZE (16ULL * 1024 * 1024)
#define USER_MAX_WAD_PAGES (USER_MAX_WAD_SIZE / USER_PAGE_SIZE)

struct user_heap_allocation {
    uint64_t base;
    uint32_t first_page;
    uint32_t page_count;
    bool active;
};

extern uint8_t user_demo_start[];
extern uint8_t user_demo_end[];
extern uint8_t user_doom_start[];
extern uint8_t user_doom_end[];
extern uint64_t user_saved_rsp;
extern void user_enter(uint64_t entry, uint64_t stack, uint64_t page_table);

static uint64_t *user_page_table;
static uint64_t user_code_physical[USER_MAX_CODE_PAGES];
static uint64_t user_doom_physical[USER_DOOM_MAX_CODE_PAGES];
static uint64_t user_stack_physical[USER_STACK_PAGES];
static uint32_t user_code_page_count;
static uint32_t user_doom_page_count;
static uint64_t user_code_size;
static uint64_t user_doom_size;
static uint8_t user_interrupt_stack[16384] __attribute__((aligned(16)));
static uint64_t user_wad_physical[USER_MAX_WAD_PAGES];
static uint32_t user_wad_page_count;
static uint64_t user_wad_size;
static uint64_t user_heap_physical[USER_HEAP_PAGE_COUNT];
static bool user_heap_used[USER_HEAP_PAGE_COUNT];
static struct user_heap_allocation
    user_heap_allocations[USER_MAX_ALLOCATIONS];

static bool user_range_valid(uint64_t pointer, uint64_t length) {
    uint64_t code_limit =
        USER_CODE_BASE + (uint64_t)user_code_page_count * USER_PAGE_SIZE;
    uint64_t doom_code_limit =
        USER_DOOM_CODE_BASE + (uint64_t)user_doom_page_count * USER_PAGE_SIZE;
    uint64_t stack_base = USER_STACK_TOP - USER_STACK_PAGES * USER_PAGE_SIZE;
    if (pointer >= USER_CODE_BASE && pointer <= code_limit &&
        length <= code_limit - pointer) {
        return true;
    }
    if (pointer >= USER_DOOM_CODE_BASE && pointer <= doom_code_limit &&
        length <= doom_code_limit - pointer) {
        return true;
    }
    if (pointer >= USER_WAD_BASE && pointer <= USER_WAD_BASE + user_wad_size &&
        length <= USER_WAD_BASE + user_wad_size - pointer) {
        return true;
    }
    if (pointer >= stack_base && pointer <= USER_STACK_TOP &&
        length <= USER_STACK_TOP - pointer) {
        return true;
    }
    for (uint32_t index = 0; index < USER_MAX_ALLOCATIONS; index++) {
        const struct user_heap_allocation *allocation =
            &user_heap_allocations[index];
        uint64_t allocation_end =
            allocation->base +
            (uint64_t)allocation->page_count * USER_PAGE_SIZE;
        if (allocation->active && pointer >= allocation->base &&
            pointer <= allocation_end && length <= allocation_end - pointer) {
            return true;
        }
    }
    return false;
}

static void user_heap_reset(void) {
    if (user_page_table == NULL) {
        return;
    }
    for (uint32_t index = 0; index < USER_MAX_ALLOCATIONS; index++) {
        struct user_heap_allocation *allocation =
            &user_heap_allocations[index];
        if (!allocation->active) {
            continue;
        }
        for (uint32_t page = 0; page < allocation->page_count; page++) {
            uint32_t heap_page = allocation->first_page + page;
            uint64_t address =
                USER_HEAP_BASE + (uint64_t)heap_page * USER_PAGE_SIZE;
            vmm_unmap(address, user_page_table);
            pmm_free_page(user_heap_physical[heap_page]);
            user_heap_physical[heap_page] = 0;
            user_heap_used[heap_page] = false;
        }
        allocation->active = false;
    }
}

static bool doom_wad_file_valid(const struct limine_file *file) {
    if (file == NULL || file->address == NULL || file->size < 12 ||
        file->size > USER_MAX_WAD_SIZE) {
        return false;
    }

    const uint8_t *bytes = (const uint8_t *)file->address;
    if (bytes[0] != 'I' || bytes[1] != 'W' || bytes[2] != 'A' ||
        bytes[3] != 'D') {
        return false;
    }

    uint64_t lump_count = (uint64_t)bytes[4] |
                          ((uint64_t)bytes[5] << 8) |
                          ((uint64_t)bytes[6] << 16) |
                          ((uint64_t)bytes[7] << 24);
    uint64_t directory_offset = (uint64_t)bytes[8] |
                                ((uint64_t)bytes[9] << 8) |
                                ((uint64_t)bytes[10] << 16) |
                                ((uint64_t)bytes[11] << 24);
    return lump_count != 0 && directory_offset <= file->size &&
           lump_count <= (file->size - directory_offset) / 16;
}

static bool path_is_doom_wad(const char *path) {
    if (path == NULL) {
        return false;
    }
    const char *filename = path;
    for (const char *character = path; *character != '\0'; character++) {
        if (*character == '/' || *character == '\\') {
            filename = character + 1;
        }
    }

    static const char expected[] = "doom1.wad";
    for (uint32_t index = 0; expected[index] != '\0'; index++) {
        char character = filename[index];
        if (character == '\0') {
            return false;
        }
        if (character >= 'A' && character <= 'Z') {
            character += 'a' - 'A';
        }
        if (character != expected[index]) {
            return false;
        }
    }
    return filename[sizeof(expected) - 1] == '\0';
}

static struct limine_file *find_doom_wad(void) {
    struct limine_module_response *response = module_request.response;
    if (response == NULL || response->modules == NULL ||
        response->module_count > 128) {
        return NULL;
    }

    for (uint64_t index = 0; index < response->module_count; index++) {
        struct limine_file *file = response->modules[index];
        if (file != NULL && path_is_doom_wad(file->path) &&
            doom_wad_file_valid(file)) {
            return file;
        }
    }
    return NULL;
}

bool user_mode_doom_available(void) {
    return find_doom_wad() != NULL;
}

static void user_doom_unmap(void) {
    if (user_page_table == NULL) {
        return;
    }
    for (uint32_t page = 0; page < user_doom_page_count; page++) {
        vmm_unmap(USER_DOOM_CODE_BASE + (uint64_t)page * USER_PAGE_SIZE,
                  user_page_table);
        pmm_free_page(user_doom_physical[page]);
        user_doom_physical[page] = 0;
    }
    user_doom_page_count = 0;
    user_doom_size = 0;

    for (uint32_t page = 0; page < user_wad_page_count; page++) {
        vmm_unmap(USER_WAD_BASE + (uint64_t)page * USER_PAGE_SIZE,
                  user_page_table);
        pmm_free_page(user_wad_physical[page]);
        user_wad_physical[page] = 0;
    }
    user_wad_page_count = 0;
    user_wad_size = 0;
}

static bool user_doom_map_image(void) {
    user_doom_size = (uint64_t)(user_doom_end - user_doom_start);
    uint64_t page_count =
        (user_doom_size + USER_PAGE_SIZE - 1) / USER_PAGE_SIZE;
    if (user_doom_size == 0 || page_count > USER_DOOM_MAX_CODE_PAGES) {
        user_doom_size = 0;
        return false;
    }

    for (uint32_t page = 0; page < page_count; page++) {
        uint64_t physical = pmm_alloc_page();
        if (physical == 0) {
            user_doom_unmap();
            return false;
        }
        user_doom_physical[page] = physical;
        uint8_t *destination =
            (uint8_t *)(physical + hhdm_request.response->offset);
        memset(destination, 0, USER_PAGE_SIZE);
        uint64_t source_offset = (uint64_t)page * USER_PAGE_SIZE;
        uint64_t copy_size = user_doom_size - source_offset;
        if (copy_size > USER_PAGE_SIZE) {
            copy_size = USER_PAGE_SIZE;
        }
        memcpy(destination, user_doom_start + source_offset, copy_size);
        vmm_map_flags(USER_DOOM_CODE_BASE + (uint64_t)page * USER_PAGE_SIZE,
                      physical, user_page_table,
                      VMM_PRESENT | VMM_WRITE | VMM_USER);
        user_doom_page_count++;
    }
    return true;
}

static bool user_doom_map_wad(void) {
    struct limine_file *file = find_doom_wad();
    if (file == NULL) {
        return false;
    }

    uint64_t page_count =
        (file->size + USER_PAGE_SIZE - 1) / USER_PAGE_SIZE;
    const uint8_t *source = (const uint8_t *)file->address;
    for (uint32_t page = 0; page < page_count; page++) {
        uint64_t physical = pmm_alloc_page();
        if (physical == 0) {
            user_doom_unmap();
            return false;
        }
        user_wad_physical[page] = physical;
        uint8_t *destination =
            (uint8_t *)(physical + hhdm_request.response->offset);
        memset(destination, 0, USER_PAGE_SIZE);
        uint64_t source_offset = (uint64_t)page * USER_PAGE_SIZE;
        uint64_t copy_size = file->size - source_offset;
        if (copy_size > USER_PAGE_SIZE) {
            copy_size = USER_PAGE_SIZE;
        }
        memcpy(destination, source + source_offset, copy_size);
        vmm_map_flags(USER_WAD_BASE + (uint64_t)page * USER_PAGE_SIZE,
                      physical, user_page_table, VMM_PRESENT | VMM_USER);
        user_wad_page_count++;
    }
    user_wad_size = file->size;
    return true;
}

static uint64_t user_heap_allocate(uint64_t size) {
    if (size == 0 || size > USER_MAX_ALLOCATION_SIZE ||
        size > UINT64_MAX - (USER_PAGE_SIZE - 1)) {
        return UINT64_MAX;
    }
    uint32_t page_count =
        (uint32_t)((size + USER_PAGE_SIZE - 1) / USER_PAGE_SIZE);
    uint32_t allocation_index = USER_MAX_ALLOCATIONS;
    for (uint32_t index = 0; index < USER_MAX_ALLOCATIONS; index++) {
        if (!user_heap_allocations[index].active) {
            allocation_index = index;
            break;
        }
    }
    if (allocation_index == USER_MAX_ALLOCATIONS) {
        return UINT64_MAX;
    }

    uint32_t first_page = USER_HEAP_PAGE_COUNT;
    for (uint32_t start = 0; start + page_count <= USER_HEAP_PAGE_COUNT;
         start++) {
        uint32_t page = 0;
        while (page < page_count && !user_heap_used[start + page]) {
            page++;
        }
        if (page == page_count) {
            first_page = start;
            break;
        }
        start += page;
    }
    if (first_page == USER_HEAP_PAGE_COUNT) {
        return UINT64_MAX;
    }

    uint32_t allocated = 0;
    for (; allocated < page_count; allocated++) {
        uint64_t physical = pmm_alloc_page();
        if (physical == 0) {
            break;
        }
        uint32_t heap_page = first_page + allocated;
        memset((void *)(physical + hhdm_request.response->offset), 0,
               USER_PAGE_SIZE);
        user_heap_physical[heap_page] = physical;
        user_heap_used[heap_page] = true;
        vmm_map_flags(USER_HEAP_BASE + (uint64_t)heap_page * USER_PAGE_SIZE,
                      physical, user_page_table,
                      VMM_PRESENT | VMM_WRITE | VMM_USER | VMM_NX);
    }
    if (allocated != page_count) {
        while (allocated != 0) {
            uint32_t heap_page = first_page + --allocated;
            uint64_t address =
                USER_HEAP_BASE + (uint64_t)heap_page * USER_PAGE_SIZE;
            vmm_unmap(address, user_page_table);
            pmm_free_page(user_heap_physical[heap_page]);
            user_heap_physical[heap_page] = 0;
            user_heap_used[heap_page] = false;
        }
        return UINT64_MAX;
    }

    uint64_t base = USER_HEAP_BASE + (uint64_t)first_page * USER_PAGE_SIZE;
    user_heap_allocations[allocation_index] =
        (struct user_heap_allocation){base, first_page, page_count, true};
    return base;
}

static bool user_heap_free(uint64_t base) {
    for (uint32_t index = 0; index < USER_MAX_ALLOCATIONS; index++) {
        struct user_heap_allocation *allocation =
            &user_heap_allocations[index];
        if (!allocation->active || allocation->base != base) {
            continue;
        }
        for (uint32_t page = 0; page < allocation->page_count; page++) {
            uint32_t heap_page = allocation->first_page + page;
            uint64_t address =
                USER_HEAP_BASE + (uint64_t)heap_page * USER_PAGE_SIZE;
            vmm_unmap(address, user_page_table);
            pmm_free_page(user_heap_physical[heap_page]);
            user_heap_physical[heap_page] = 0;
            user_heap_used[heap_page] = false;
        }
        allocation->active = false;
        return true;
    }
    return false;
}

static bool initialize_user_address_space(void) {
    if (user_page_table != NULL) {
        return true;
    }

    user_code_size = (uint64_t)(user_demo_end - user_demo_start);
    if (user_code_size == 0) {
        return false;
    }
    uint64_t code_pages =
        (user_code_size + USER_PAGE_SIZE - 1) / USER_PAGE_SIZE;
    if (code_pages > USER_MAX_CODE_PAGES) {
        return false;
    }

    uint64_t root_physical = pmm_alloc_page();
    if (root_physical == 0) {
        return false;
    }
    uint32_t allocated_code_pages = 0;
    uint32_t allocated_stack_pages = 0;
    for (; allocated_code_pages < code_pages; allocated_code_pages++) {
        user_code_physical[allocated_code_pages] = pmm_alloc_page();
        if (user_code_physical[allocated_code_pages] == 0) {
            goto allocation_failed;
        }
    }
    for (; allocated_stack_pages < USER_STACK_PAGES;
         allocated_stack_pages++) {
        user_stack_physical[allocated_stack_pages] = pmm_alloc_page();
        if (user_stack_physical[allocated_stack_pages] == 0) {
            goto allocation_failed;
        }
    }

    uint64_t hhdm_offset = hhdm_request.response->offset;
    uint64_t *new_page_table =
        (uint64_t *)(root_physical + hhdm_offset);
    uint64_t kernel_cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(kernel_cr3));
    uint64_t *kernel_page_table =
        (uint64_t *)((kernel_cr3 & ~0xFFFULL) + hhdm_offset);
    memset(new_page_table, 0, USER_PAGE_SIZE);
    for (uint32_t index = 256; index < 512; index++) {
        new_page_table[index] = kernel_page_table[index];
    }

    for (uint32_t page = 0; page < code_pages; page++) {
        uint8_t *destination =
            (uint8_t *)(user_code_physical[page] + hhdm_offset);
        uint64_t source_offset = (uint64_t)page * USER_PAGE_SIZE;
        uint64_t copy_size = user_code_size - source_offset;
        if (copy_size > USER_PAGE_SIZE) {
            copy_size = USER_PAGE_SIZE;
        }
        memset(destination, 0, USER_PAGE_SIZE);
        for (uint64_t index = 0; index < copy_size; index++) {
            destination[index] = user_demo_start[source_offset + index];
        }
        vmm_map_flags(USER_CODE_BASE + (uint64_t)page * USER_PAGE_SIZE,
                      user_code_physical[page], new_page_table,
                      VMM_PRESENT | VMM_WRITE | VMM_USER);
    }

    uint64_t user_stack_base =
        USER_STACK_TOP - USER_STACK_PAGES * USER_PAGE_SIZE;
    for (uint32_t page = 0; page < USER_STACK_PAGES; page++) {
        memset((void *)(user_stack_physical[page] + hhdm_offset), 0,
               USER_PAGE_SIZE);
        vmm_map_flags(user_stack_base + (uint64_t)page * USER_PAGE_SIZE,
                      user_stack_physical[page], new_page_table,
                      VMM_PRESENT | VMM_WRITE | VMM_USER);
    }

    user_code_page_count = (uint32_t)code_pages;
    user_page_table = new_page_table;
    return true;

allocation_failed:
    for (uint32_t page = 0; page < allocated_code_pages; page++) {
        pmm_free_page(user_code_physical[page]);
    }
    for (uint32_t page = 0; page < allocated_stack_pages; page++) {
        pmm_free_page(user_stack_physical[page]);
    }
    pmm_free_page(root_physical);
    return false;
}

void user_mode_run_gui(void) {
    if (!initialize_user_address_space()) {
        shell_write_output("Could not prepare the ring-3 GUI address space.\n");
        return;
    }

    gdt_set_rsp0((uint64_t)(user_interrupt_stack + sizeof(user_interrupt_stack)));
    uint64_t user_entry =
        USER_CODE_BASE + ((uint64_t)user_demo_start & (USER_PAGE_SIZE - 1));
    user_enter(user_entry, USER_STACK_TOP - sizeof(uint64_t),
               (uint64_t)user_page_table - hhdm_request.response->offset);
    user_heap_reset();
}

static void enable_user_sse(void) {
    uint64_t cr0;
    uint64_t cr4;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 &= ~((1ULL << 2) | (1ULL << 3));
    cr0 |= 1ULL << 1;
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");

    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= (1ULL << 9) | (1ULL << 10);
    __asm__ volatile("mov %0, %%cr4" : : "r"(cr4) : "memory");

    uint32_t mxcsr = 0x1F80;
    __asm__ volatile("ldmxcsr %0" : : "m"(mxcsr));
}

void user_mode_run_doom(void) {
    if (!user_mode_doom_available()) {
        shell_write_output(
            "Doom needs a valid DOOM1.WAD boot module; rebuild with DOOM_WAD.\n");
        return;
    }
    if (!initialize_user_address_space()) {
        shell_write_output("Could not prepare the Doom userspace address space.\n");
        return;
    }
    if (!user_doom_map_image()) {
        user_doom_unmap();
        shell_write_output("Could not map the Doom userspace image.\n");
        return;
    }
    if (!user_doom_map_wad()) {
        user_doom_unmap();
        shell_write_output("Could not map the Doom IWAD into userspace.\n");
        return;
    }

    graphics_cursor_hide();
    gdt_set_rsp0((uint64_t)(user_interrupt_stack + sizeof(user_interrupt_stack)));
    enable_user_sse();
    user_enter(USER_DOOM_CODE_BASE, USER_STACK_TOP - sizeof(uint64_t),
               (uint64_t)user_page_table - hhdm_request.response->offset);
    user_heap_reset();
    user_doom_unmap();
}

void user_mode_run_demo(void) {
    user_mode_run_gui();
}

void user_mode_syscall(struct interrupt_frame *frame) {
    if ((frame->cs & 3) != 3) {
        return;
    }
    switch (frame->rax) {
        case USER_SYSCALL_WRITE: {
            uint64_t pointer = frame->rdi;
            uint64_t length = frame->rsi;
            if (length > 256 || !user_range_valid(pointer, length)) {
                frame->rax = UINT64_MAX;
                return;
            }

            char buffer[257];
            const char *user_text = (const char *)pointer;
            for (uint64_t index = 0; index < length; index++) {
                buffer[index] = user_text[index];
            }
            buffer[length] = '\0';
            shell_write_output(buffer);
            frame->rax = length;
            return;
        }
        case USER_SYSCALL_EXIT:
            frame->exception = USER_FRAME_EXIT;
            return;
        case USER_SYSCALL_SCREEN:
            frame->rax = width;
            frame->rdx = height;
            return;
        case USER_SYSCALL_FILL_RECT:
            graphics_cursor_hide();
            if (frame->rdi <= UINT32_MAX && frame->rsi <= UINT32_MAX &&
                frame->rdx <= UINT32_MAX && frame->rcx <= UINT32_MAX &&
                frame->r8 <= UINT32_MAX) {
                graphics_fill_rect((uint32_t)frame->rdi, (uint32_t)frame->rsi,
                                   (uint32_t)frame->rdx, (uint32_t)frame->rcx,
                                   (uint32_t)frame->r8);
            }
            frame->rax = 0;
            return;
        case USER_SYSCALL_DRAW_TEXT: {
            uint64_t pointer = frame->rdx;
            uint64_t length = frame->rcx;
            if (frame->rdi >= width || frame->rsi >= height ||
                frame->r8 > UINT32_MAX || frame->r9 > UINT32_MAX ||
                length > 128 || !user_range_valid(pointer, length)) {
                frame->rax = UINT64_MAX;
                return;
            }
            const char *text = (const char *)pointer;
            graphics_cursor_hide();
            uint32_t column = (uint32_t)frame->rdi / 8;
            uint32_t row = (uint32_t)frame->rsi / 16;
            for (uint64_t index = 0; index < length; index++) {
                put_char(column + (uint32_t)index, row, text[index],
                         (uint32_t)frame->r8, (uint32_t)frame->r9);
            }
            frame->rax = length;
            return;
        }
        case USER_SYSCALL_CURSOR_SHOW:
            if (frame->rdi >= width || frame->rsi >= height ||
                frame->rdi > UINT32_MAX || frame->rsi > UINT32_MAX) {
                frame->rax = UINT64_MAX;
                return;
            }
            graphics_cursor_show((uint32_t)frame->rdi, (uint32_t)frame->rsi);
            frame->rax = 0;
            return;
        case USER_SYSCALL_CURSOR_HIDE:
            graphics_cursor_hide();
            frame->rax = 0;
            return;
        case USER_SYSCALL_FPS_FRAME:
            graphics_fpscounter_present();
            frame->rax = 0;
            return;
        case USER_SYSCALL_NET_READY:
            frame->rax = network_is_ready() ? 1 : 0;
            return;
        case USER_SYSCALL_HTTP_GET: {
            uint64_t url_ptr = frame->rdi;
            uint64_t out_ptr = frame->rsi;
            uint64_t capacity = frame->rdx;
            uint64_t len_ptr = frame->rcx;
            if (capacity == 0 || capacity > 262144 ||
                !user_range_valid(url_ptr, 1) ||
                !user_range_valid(out_ptr, capacity) ||
                !user_range_valid(len_ptr, sizeof(size_t))) {
                frame->rax = UINT64_MAX;
                return;
            }
            char url_buf[256];
            const char *user_url = (const char *)url_ptr;
            size_t url_len = 0;
            while (url_len + 1 < sizeof(url_buf) &&
                   user_range_valid(url_ptr + url_len, 1)) {
                char c = user_url[url_len];
                url_buf[url_len] = c;
                if (c == '\0') break;
                url_len++;
            }
            url_buf[url_len] = '\0';
            size_t received_len = 0;
            bool ok = network_http_get(url_buf, (char *)out_ptr,
                                       (size_t)capacity, &received_len);
            *(size_t *)len_ptr = received_len;
            frame->rax = ok ? 0 : UINT64_MAX;
            return;
        }
        case USER_SYSCALL_BLIT_RECT: {
            uint64_t px_ptr = frame->rdi;
            uint64_t dst_x = frame->rsi;
            uint64_t dst_y = frame->rdx;
            uint64_t rect_w = frame->rcx;
            uint64_t rect_h = frame->r8;
            if (rect_w == 0 || rect_w > 1024 || rect_h == 0 || rect_h > 768 ||
                rect_w > UINT64_MAX / rect_h / sizeof(uint32_t) ||
                !user_range_valid(px_ptr, rect_w * rect_h * sizeof(uint32_t))) {
                frame->rax = UINT64_MAX;
                return;
            }
            graphics_cursor_hide();
            graphics_blit_rect((const uint32_t *)px_ptr, (uint32_t)dst_x,
                               (uint32_t)dst_y, (uint32_t)rect_w,
                               (uint32_t)rect_h);
            frame->rax = 0;
            return;
        }
        case USER_SYSCALL_MEMORY_ALLOCATE:
            frame->rax = user_heap_allocate(frame->rdi);
            return;
        case USER_SYSCALL_MEMORY_FREE:
            frame->rax = user_heap_free(frame->rdi) ? 0 : UINT64_MAX;
            return;
        case USER_SYSCALL_SLEEP:
            if (frame->rdi > 60000) {
                frame->rax = UINT64_MAX;
                return;
            }
            sleep(frame->rdi);
            frame->rax = 0;
            return;
        case USER_SYSCALL_GET_TIME: {
            uint64_t ticks_per_millisecond = tsc_get_freq() / 1000;
            if (ticks_per_millisecond == 0) {
                frame->rax = UINT64_MAX;
                return;
            }
            frame->rax = rdtsc() / ticks_per_millisecond;
            return;
        }
        case USER_SYSCALL_GET_WAD:
            if (user_wad_size == 0) {
                frame->rax = UINT64_MAX;
                return;
            }
            frame->rax = USER_WAD_BASE;
            frame->rdx = user_wad_size;
            return;
        case USER_SYSCALL_BLIT: {
            uint64_t source_width = frame->rsi;
            uint64_t source_height = frame->rdx;
            if (source_width == 0 || source_width > 1024 ||
                source_height == 0 || source_height > 768 ||
                source_width > UINT64_MAX / source_height / sizeof(uint32_t) ||
                !user_range_valid(frame->rdi,
                                  source_width * source_height *
                                      sizeof(uint32_t))) {
                frame->rax = UINT64_MAX;
                return;
            }
            graphics_cursor_hide();
            graphics_blit((const uint32_t *)frame->rdi,
                          (uint32_t)source_width, (uint32_t)source_height);
            frame->rax = 0;
            return;
        }
        case USER_SYSCALL_MOUSE_EVENT: {
            struct mouse_event event;
            if (!mouse_read_event(&event)) {
                frame->rax = 0;
                return;
            }
            frame->rax = USER_EVENT_AVAILABLE |
                         ((uint64_t)event.buttons << 16) |
                         ((uint64_t)(uint8_t)event.dy << 8) |
                         (uint8_t)event.dx;
            return;
        }
        case USER_SYSCALL_KEY_EVENT: {
            struct keyboard_event event;
            bool has_event = keyboard_read_event(&event);
            if (keyboard_take_app_exit()) {
                frame->exception = USER_FRAME_EXIT;
                return;
            }
            if (!has_event) {
                frame->rax = 0;
                return;
            }
            frame->rax = USER_EVENT_AVAILABLE |
                         (event.pressed ? USER_KEY_PRESSED : 0) |
                         (event.extended ? USER_KEY_EXTENDED : 0) |
                         ((uint64_t)(uint8_t)event.character << 16) |
                         ((uint64_t)event.scancode <<
                          USER_KEY_SCANCODE_SHIFT);
            return;
        }
        case USER_SYSCALL_SHELL_COMMAND: {
            char command[USER_MAX_COMMAND];
            char output[USER_MAX_OUTPUT];
            uint64_t command_pointer = frame->rdi;
            uint64_t output_pointer = frame->rsi;
            uint64_t output_capacity = frame->rdx;
            if (output_capacity > USER_MAX_OUTPUT ||
                !user_range_valid(command_pointer, 1) ||
                !user_range_valid(output_pointer, output_capacity)) {
                frame->rax = UINT64_MAX;
                return;
            }

            uint64_t length = 0;
            while (length < sizeof(command) - 1 &&
                   user_range_valid(command_pointer + length, 1) &&
                   ((const char *)command_pointer)[length] != '\0') {
                command[length] = ((const char *)command_pointer)[length];
                length++;
            }
            if (length == sizeof(command) - 1 ||
                !user_range_valid(command_pointer + length, 1) ||
                ((const char *)command_pointer)[length] != '\0') {
                frame->rax = UINT64_MAX;
                return;
            }
            command[length] = '\0';
            for (uint64_t index = 0; index < sizeof(output); index++) {
                output[index] = '\0';
            }
            size_t output_length =
                shell_execute_user_command(command, output, sizeof(output));
            if (output_length > output_capacity) {
                output_length = output_capacity;
            }
            for (size_t index = 0; index < output_length; index++) {
                ((char *)output_pointer)[index] = output[index];
            }
            if (shell_gui_app_pending()) {
                uint32_t app_id = shell_take_gui_app_request();
                frame->rax = USER_GUI_APP_LAUNCH_MARKER | app_id;
                return;
            }
            frame->rax = output_length;
            return;
        }
        case USER_SYSCALL_LAUNCH_APP:
            if (shell_request_gui_app(frame->rdi)) {
                uint32_t app_id = shell_take_gui_app_request();
                frame->rax = USER_GUI_APP_LAUNCH_MARKER | app_id;
            } else {
                frame->rax = UINT64_MAX;
            }
            return;
        default:
            frame->rax = UINT64_MAX;
            return;
    }
}

void user_mode_abort(struct interrupt_frame *frame) {
    char buffer[32];
    shell_write_output("Ring-3 program faulted; returning to the shell. Vector: ");
    int_to_base_string(frame->exception, buffer, 16);
    shell_write_output(buffer);
    shell_write_output("\n");
    frame->exception = USER_FRAME_EXIT;
}
