#pragma once
/* Host stand-in for ESP-IDF's esp_err.h: only the codes board.c uses. The
   values are the stubs' own, not ESP-IDF's. */
#define ESP_FAIL (-1)
#define ESP_ERR_NVS_NOT_FOUND 1
#define ESP_ERR_INVALID_VERSION 2
#define ESP_ERR_INVALID_SIZE 3
#define ESP_ERR_INVALID_ARG 4
#define ESP_ERR_NOT_SUPPORTED 5
