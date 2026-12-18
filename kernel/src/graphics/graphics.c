#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "graphics.h"
#include "../requests/requests.h"
#include "../mm/pmm.h"
#include "../terminal/font.h"
#include "../devices/tsc/tsc.h"
struct limine_framebuffer *fb;
uint64_t width;
uint64_t height;

static uint32_t cursor_underlay[20][16];
static uint32_t cursor_x;
static uint32_t cursor_y;
static bool cursor_visible;
static uint32_t *render_buffer;
static bool virtio_gpu_active;

extern uint64_t virtio_gpu_init(uint64_t source, uint32_t screen_width,
                                uint32_t screen_height, uint32_t source_pitch);
extern bool virtio_gpu_present(void);

uint64_t kernel_hhdm_offset(void) {
 return hhdm_request.response->offset;
}

#define FPS_OVERLAY_WIDTH 60
#define FPS_OVERLAY_HEIGHT 18
#define FPS_TEXT_WIDTH 56

static uint32_t fps_underlay[FPS_OVERLAY_HEIGHT][FPS_OVERLAY_WIDTH];
static bool fps_overlay_mask[FPS_OVERLAY_HEIGHT][FPS_OVERLAY_WIDTH];
static bool fps_counter_enabled;
static bool fps_overlay_visible;
static uint32_t fps_overlay_x;
static uint32_t fps_overlay_y;
static uint32_t fps_overlay_width;
static uint32_t fps_overlay_height;
static uint32_t fps_value;
static uint32_t fps_frame_count;
static uint64_t fps_window_start;

static uint32_t *framebuffer_address(void) {
 return render_buffer != NULL ? render_buffer : (uint32_t *)fb->address;
}

static size_t framebuffer_stride(void) {
 return render_buffer != NULL ? (size_t)fb->width
                              : fb->pitch / sizeof(uint32_t);
}

static void put_pixel_raw(uint32_t x, uint32_t y, uint32_t color) {
 framebuffer_address()[y * framebuffer_stride() + x] = color;
}

static void fill_rect_raw(uint32_t x, uint32_t y, uint32_t rect_width,
                          uint32_t rect_height, uint32_t color) {
 uint32_t *framebuffer = framebuffer_address();
 size_t pitch_stride = framebuffer_stride();
 for (uint32_t row = 0; row < rect_height; row++) {
  uint32_t *pixels = framebuffer + (y + row) * pitch_stride + x;
  for (uint32_t column = 0; column < rect_width; column++) {
   pixels[column] = color;
  }
 }
}

static bool fps_overlay_contains(uint32_t x, uint32_t y) {
 return fps_overlay_visible && x >= fps_overlay_x && y >= fps_overlay_y &&
        x - fps_overlay_x < fps_overlay_width &&
        y - fps_overlay_y < fps_overlay_height;
}

static void fps_restore_overlay(void) {
 if (!fps_overlay_visible) return;
 for (uint32_t y = 0; y < fps_overlay_height; y++) {
  for (uint32_t x = 0; x < fps_overlay_width; x++) {
   if (fps_overlay_mask[y][x]) {
    put_pixel_raw(fps_overlay_x + x, fps_overlay_y + y,
                  fps_underlay[y][x]);
    fps_overlay_mask[y][x] = false;
   }
  }
 }
}

static void fps_capture_underlay(void) {
 uint32_t *framebuffer = framebuffer_address();
 size_t pitch_stride = framebuffer_stride();
 for (uint32_t y = 0; y < fps_overlay_height; y++) {
  for (uint32_t x = 0; x < fps_overlay_width; x++) {
   fps_underlay[y][x] =
       framebuffer[(fps_overlay_y + y) * pitch_stride + fps_overlay_x + x];
  }
 }
}

static void fps_draw_pixel(uint32_t x, uint32_t y, uint32_t color) {
 if (x >= fps_overlay_width || y >= fps_overlay_height) return;
 fps_overlay_mask[y][x] = true;
 put_pixel_raw(fps_overlay_x + x, fps_overlay_y + y, color);
}

static void fps_draw_overlay(void) {
 if (!fps_counter_enabled || !fps_overlay_visible) return;
 fps_restore_overlay();

 char text[8] = {'F', 'P', 'S', ' ', '0', '0', '0', '\0'};
 uint32_t value = fps_value > 999 ? 999 : fps_value;
 text[4] = (char)('0' + value / 100);
 text[5] = (char)('0' + value / 10 % 10);
 text[6] = (char)('0' + value % 10);
 uint32_t glyph_height = font[3];
 if (glyph_height == 0 || glyph_height > FPS_OVERLAY_HEIGHT - 2) return;

 for (uint32_t index = 0; index < 7; index++) {
  const unsigned char *glyph =
      font + 4 + (uint32_t)(uint8_t)text[index] * glyph_height;
  for (uint32_t row = 0; row < glyph_height; row++) {
   uint8_t bits = glyph[row];
   for (uint32_t column = 0; column < 8; column++) {
    if (bits & (0x80 >> column)) {
     uint32_t x = 2 + index * 8 + column;
     uint32_t y = 1 + row;
     if (x + 1 < FPS_TEXT_WIDTH && y + 1 < FPS_OVERLAY_HEIGHT) {
      fps_draw_pixel(x + 1, y + 1, 0x101010);
     }
    }
   }
  }
 }
 for (uint32_t index = 0; index < 7; index++) {
  const unsigned char *glyph =
      font + 4 + (uint32_t)(uint8_t)text[index] * glyph_height;
  uint32_t color = index < 3 ? 0x7CFC9A : 0xFFFFFF;
  for (uint32_t row = 0; row < glyph_height; row++) {
   uint8_t bits = glyph[row];
   for (uint32_t column = 0; column < 8; column++) {
    if (bits & (0x80 >> column)) {
     fps_draw_pixel(2 + index * 8 + column, 1 + row, color);
    }
   }
  }
 }
}

 void graphics_init(void){
  fb = framebuffer_request.response->framebuffers[0];
  // Limine picks the pixels; we just try not to make them regret it.
  width = fb->width;
  height = fb->height;
   render_buffer = NULL;
  virtio_gpu_active = false;
  fps_overlay_x = width > FPS_TEXT_WIDTH + 8
                      ? (uint32_t)(width - FPS_TEXT_WIDTH - 8)
                      : 0;
  fps_overlay_y = height > FPS_OVERLAY_HEIGHT + 4 ? 4 : 0;
  fps_overlay_width = (uint32_t)width - fps_overlay_x;
  if (fps_overlay_width > FPS_OVERLAY_WIDTH) {
   fps_overlay_width = FPS_OVERLAY_WIDTH;
  }
  fps_overlay_height = (uint32_t)height - fps_overlay_y;
  if (fps_overlay_height > FPS_OVERLAY_HEIGHT) {
   fps_overlay_height = FPS_OVERLAY_HEIGHT;
  }
 }

bool graphics_virtio_gpu_init(void) {
  uint64_t address = virtio_gpu_init((uint64_t)fb->address, (uint32_t)width,
                                     (uint32_t)height, (uint32_t)fb->pitch);
  if (address == 0) {
   virtio_gpu_active = false;
   return false;
  }
  render_buffer = (uint32_t *)address;
  virtio_gpu_active = true;
  graphics_fpscounter_present();
  return render_buffer != NULL;
}

bool graphics_backbuffer_init(void) {
  if (render_buffer != NULL) return true;
  if (fb == NULL || width == 0 || height == 0) return false;
  if (width > SIZE_MAX / sizeof(uint32_t) / height) return false;

  size_t buffer_bytes = (size_t)width * (size_t)height * sizeof(uint32_t);
  uint64_t page_count = (buffer_bytes + 4095) / 4096;
  uint64_t physical = pmm_alloc_contiguous_pages(page_count);
  if (physical == 0) return false;

  uint32_t *backbuffer = (uint32_t *)(physical + kernel_hhdm_offset());
  const uint32_t *source = (const uint32_t *)fb->address;
  size_t source_stride = fb->pitch / sizeof(uint32_t);
  for (uint32_t y = 0; y < (uint32_t)height; y++) {
   for (uint32_t x = 0; x < (uint32_t)width; x++) {
    backbuffer[(size_t)y * (size_t)width + x] =
        source[(size_t)y * source_stride + x];
   }
  }

  render_buffer = backbuffer;
  if (fps_overlay_visible) {
   fps_capture_underlay();
   fps_draw_overlay();
  }
  return true;
}

//X: The X coordinate
//Y: The Y coordinate
//color: The color of the pixel to be drawn in RGB
void put_pixel(uint32_t x, uint32_t y, uint32_t color){
 if (x >= fb->width || y >= fb->height) return;
 if (fps_overlay_contains(x, y)) {
  uint32_t overlay_x = x - fps_overlay_x;
  uint32_t overlay_y = y - fps_overlay_y;
  fps_underlay[overlay_y][overlay_x] = color;
  if (fps_overlay_mask[overlay_y][overlay_x]) return;
 }
 put_pixel_raw(x, y, color);
}
void graphics_fill_rect(uint32_t x, uint32_t y, uint32_t rect_width,
                        uint32_t rect_height, uint32_t color) {
 if (x >= fb->width || y >= fb->height) return;
 if (rect_width > fb->width - x) rect_width = fb->width - x;
 if (rect_height > fb->height - y) rect_height = fb->height - y;
 if (rect_width == 0 || rect_height == 0) return;
 if (!fps_overlay_visible || x + rect_width <= fps_overlay_x ||
     x >= fps_overlay_x + fps_overlay_width ||
     y + rect_height <= fps_overlay_y ||
     y >= fps_overlay_y + fps_overlay_height) {
  fill_rect_raw(x, y, rect_width, rect_height, color);
  return;
 }

 uint32_t overlay_left = x > fps_overlay_x ? x : fps_overlay_x;
 uint32_t overlay_top = y > fps_overlay_y ? y : fps_overlay_y;
 uint32_t overlay_right = x + rect_width < fps_overlay_x + fps_overlay_width
                              ? x + rect_width
                              : fps_overlay_x + fps_overlay_width;
 uint32_t overlay_bottom =
     y + rect_height < fps_overlay_y + fps_overlay_height
         ? y + rect_height
         : fps_overlay_y + fps_overlay_height;
 fill_rect_raw(x, y, rect_width, overlay_top - y, color);
 fill_rect_raw(x, overlay_bottom, rect_width,
               y + rect_height - overlay_bottom, color);
 fill_rect_raw(x, overlay_top, overlay_left - x,
               overlay_bottom - overlay_top, color);
 fill_rect_raw(overlay_right, overlay_top,
               x + rect_width - overlay_right,
               overlay_bottom - overlay_top, color);
 for (uint32_t pixel_y = overlay_top; pixel_y < overlay_bottom; pixel_y++) {
  for (uint32_t pixel_x = overlay_left; pixel_x < overlay_right; pixel_x++) {
   uint32_t local_x = pixel_x - fps_overlay_x;
   uint32_t local_y = pixel_y - fps_overlay_y;
   fps_underlay[local_y][local_x] = color;
   if (!fps_overlay_mask[local_y][local_x]) {
    put_pixel_raw(pixel_x, pixel_y, color);
   }
  }
 }
}

void graphics_blit(const uint32_t *pixels, uint32_t source_width,
                   uint32_t source_height) {
 if (pixels == NULL || source_width == 0 || source_height == 0) return;

 uint32_t scale_x = (uint32_t)(fb->width / source_width);
 uint32_t scale_y = (uint32_t)(fb->height / source_height);
 uint32_t scale = scale_x < scale_y ? scale_x : scale_y;
 if (scale == 0) scale = 1;

 uint64_t scaled_width = (uint64_t)source_width * scale;
 uint64_t scaled_height = (uint64_t)source_height * scale;
 uint32_t origin_x =
     scaled_width < fb->width ? (uint32_t)((fb->width - scaled_width) / 2) : 0;
 uint32_t origin_y =
     scaled_height < fb->height ? (uint32_t)((fb->height - scaled_height) / 2)
                               : 0;
 uint32_t visible_width =
     scaled_width < fb->width ? (uint32_t)scaled_width : (uint32_t)fb->width;
 uint32_t visible_height = scaled_height < fb->height
                               ? (uint32_t)scaled_height
                               : (uint32_t)fb->height;
 uint32_t *framebuffer = framebuffer_address();
 size_t pitch_stride = framebuffer_stride();

 if (fps_overlay_visible) {
  fps_restore_overlay();
 }
 for (uint32_t source_y = 0, destination_y = 0;
      source_y < source_height && destination_y < visible_height;
      source_y++, destination_y += scale) {
  const uint32_t *source = pixels + (size_t)source_y * source_width;
  uint32_t row_copies = scale;
  if (row_copies > visible_height - destination_y) {
   row_copies = visible_height - destination_y;
  }
  for (uint32_t copy_y = 0; copy_y < row_copies; copy_y++) {
   uint32_t *destination =
       framebuffer + (origin_y + destination_y + copy_y) * pitch_stride +
       origin_x;
   for (uint32_t source_x = 0, destination_x = 0;
        source_x < source_width && destination_x < visible_width;
        source_x++) {
    uint32_t pixel = source[source_x];
    uint32_t pixel_copies = scale;
    if (pixel_copies > visible_width - destination_x) {
     pixel_copies = visible_width - destination_x;
    }
    for (uint32_t copy_x = 0; copy_x < pixel_copies; copy_x++) {
     destination[destination_x++] = pixel;
    }
   }
  }
 }
  if (fps_overlay_visible) {
   fps_capture_underlay();
  }
  graphics_fpscounter_present();
}

void graphics_blit_rect(const uint32_t *pixels, uint32_t dst_x, uint32_t dst_y,
                        uint32_t rect_width, uint32_t rect_height) {
 if (pixels == NULL || rect_width == 0 || rect_height == 0) return;
 if (dst_x >= fb->width || dst_y >= fb->height) return;
 uint32_t visible_width =
     rect_width <= fb->width - dst_x ? rect_width : (uint32_t)(fb->width - dst_x);
 uint32_t visible_height =
     rect_height <= fb->height - dst_y ? rect_height : (uint32_t)(fb->height - dst_y);
 uint32_t *framebuffer = framebuffer_address();
 size_t pitch_stride = framebuffer_stride();
 for (uint32_t row = 0; row < visible_height; row++) {
  const uint32_t *src = pixels + (size_t)row * rect_width;
  uint32_t *dst = framebuffer + (size_t)(dst_y + row) * pitch_stride + dst_x;
  for (uint32_t col = 0; col < visible_width; col++) {
   uint32_t px = dst_x + col;
   uint32_t py = dst_y + row;
   uint32_t color = src[col];
   if (fps_overlay_contains(px, py)) {
    uint32_t lx = px - fps_overlay_x;
    uint32_t ly = py - fps_overlay_y;
    fps_underlay[ly][lx] = color;
    if (fps_overlay_mask[ly][lx]) continue;
   }
   dst[col] = color;
  }
 }
}

void graphics_fpscounter_set_enabled(bool enabled) {
 if (fps_counter_enabled == enabled) return;
 if (!enabled) {
  fps_counter_enabled = false;
  fps_restore_overlay();
  fps_overlay_visible = false;
  fps_frame_count = 0;
  fps_value = 0;
  return;
 }
 fps_counter_enabled = true;
 fps_overlay_visible = true;
 fps_frame_count = 0;
 fps_value = 0;
 fps_window_start = rdtsc();
 fps_capture_underlay();
 fps_draw_overlay();
}

bool graphics_fpscounter_is_enabled(void) {
 return fps_counter_enabled;
}

void graphics_fpscounter_present(void) {
 if (fps_counter_enabled) {
  uint64_t frequency = tsc_get_freq();
  uint64_t now = rdtsc();
  if (frequency != 0 && now >= fps_window_start &&
      now - fps_window_start >= frequency) {
   uint64_t elapsed = now - fps_window_start;
   fps_value = (uint32_t)(((uint64_t)fps_frame_count * frequency) / elapsed);
   fps_frame_count = 0;
   fps_window_start = now;
  } else if (now < fps_window_start) {
   fps_frame_count = 0;
   fps_window_start = now;
  }
  if (fps_frame_count != UINT32_MAX) {
   fps_frame_count++;
  }
  fps_draw_overlay();
 }
 if (render_buffer != NULL) {
  if (virtio_gpu_active && virtio_gpu_present()) {
   return;
  }
  virtio_gpu_active = false;
  uint32_t *framebuffer = (uint32_t *)fb->address;
  size_t destination_stride = fb->pitch / sizeof(uint32_t);
  if ((((uintptr_t)framebuffer | fb->pitch | ((size_t)width * sizeof(uint32_t))) & 7) == 0) {
   size_t pairs = (size_t)width / 2;
   for (uint32_t y = 0; y < (uint32_t)height; y++) {
    const uint64_t *source64 =
        (const uint64_t *)(render_buffer + (size_t)y * (size_t)width);
    uint64_t *destination64 =
        (uint64_t *)(framebuffer + (size_t)y * destination_stride);
    for (size_t x = 0; x < pairs; x++) {
     destination64[x] = source64[x];
    }
   }
  } else {
   for (uint32_t y = 0; y < (uint32_t)height; y++) {
    for (uint32_t x = 0; x < (uint32_t)width; x++) {
     framebuffer[(size_t)y * destination_stride + x] =
         render_buffer[(size_t)y * (size_t)width + x];
    }
   }
  }
 }
}

uint32_t graphics_get_pixel(uint32_t x, uint32_t y){
 if (x >= fb->width || y >= fb->height) return 0;
 uint32_t* fb_address = framebuffer_address();
 size_t pitch_stride = framebuffer_stride();
 return fb_address[y*pitch_stride + x];
}

void graphics_cursor_hide(void) {
 if (!cursor_visible) return;
 for (uint32_t row = 0; row < 20; row++) {
  for (uint32_t column = 0; column < 16; column++) {
   uint32_t x = cursor_x + column;
   uint32_t y = cursor_y + row;
   if (x < fb->width && y < fb->height) {
    put_pixel(x, y, cursor_underlay[row][column]);
   }
  }
 }
 cursor_visible = false;
}

void graphics_cursor_show(uint32_t x, uint32_t y) {
 static const char shape[20][17] = {
  "B...............",
  "BB..............",
  "BWB.............",
  "BWWB............",
  "BWWWB...........",
  "BWWWWB..........",
  "BWWWWWB.........",
  "BWWWWWWB........",
  "BWWWWWWWB.......",
  "BWWWWWWWWB......",
  "BWWWWB..........",
  "BWWBWB..........",
  "BWB.BWB.........",
  "BB..BWB.........",
  "....BWB.........",
  ".....BB.........",
  "....BB..........",
  "....B...........",
  "................",
  "................",
 };
 graphics_cursor_hide();
 cursor_x = x;
 cursor_y = y;
 for (uint32_t row = 0; row < 20; row++) {
  for (uint32_t column = 0; column < 16; column++) {
   uint32_t pixel_x = x + column;
   uint32_t pixel_y = y + row;
   if (pixel_x >= fb->width || pixel_y >= fb->height) continue;
   cursor_underlay[row][column] = graphics_get_pixel(pixel_x, pixel_y);
   if (shape[row][column] == 'B') {
    put_pixel(pixel_x, pixel_y, 0x000000);
   } else if (shape[row][column] == 'W') {
    put_pixel(pixel_x, pixel_y, 0xFFFFFF);
   }
  }
 }
 cursor_visible = true;
}
///We7yat omak, never use this
void terminal_scroll(void) {
 graphics_fill_rect(0, 0, (uint32_t)width, (uint32_t)height, 0);
 graphics_fpscounter_present();
}
