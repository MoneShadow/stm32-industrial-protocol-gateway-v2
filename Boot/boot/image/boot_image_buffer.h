#ifndef BOOT_IMAGE_BUFFER
#define BOOT_IMAGE_BUFFER

#include <stdint.h>
#include <string.h>

extern uint8_t g_image_buffer[];

typedef enum {
    BOOT_IMAGE_SAVE_STATUS_OK = 0,
    BOOT_IMAGE_SAVE_STATUS_FULL,
    BOOT_IMAGE_SAVE_STATUS_EMPOTY,
} boot_image_save_status_t;

boot_image_save_status_t boot_image_save(uint8_t *image, size_t len);
boot_image_save_status_t boot_image_read(uint8_t *image, size_t len);

#endif
