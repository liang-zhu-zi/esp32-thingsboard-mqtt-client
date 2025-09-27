// Copyright 2022 liangzhuzhi2020@gmail.com, https://github.com/liang-zhu-zi/esp32-thingsboard-mqtt-client
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

// This file is called by ota_update.c/.h.

#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "esp_system.h"
//#include "nvs_flash.h"
//#include "esp_event.h"
#include "esp_log.h"

#include "esp_ota_ops.h"
#include "esp_flash_partitions.h"
#include "esp_partition.h"

#include "tbc_mqtt_helper.h"
//#include "protocol_examples_common.h"

typedef struct ota_fwupdate{
    const esp_partition_t *configured_partition;  // = esp_ota_get_boot_partition()

    const esp_partition_t *running_partition;     // = esp_ota_get_running_partition()
    ////bool runnning_app_was_first_boot;             // defautl false

    const esp_partition_t *update_partition;      // = esp_ota_get_next_update_partition(NULL)
    esp_ota_handle_t update_handle;

    int size;                                     // new f/w size
    bool image_header_was_checked;                // new f/w  header was checked
} ota_fwupdate_t;

static const char *TAG = "OTA_FWUPDATE";

static ota_fwupdate_t _fwupdate = {
                .configured_partition = NULL,  // = esp_ota_get_boot_partition()
                .running_partition = NULL,     // = esp_ota_get_running_partition()
                .update_partition = NULL,      // = esp_ota_get_next_update_partition(NULL)

                .update_handle = 0,
                .image_header_was_checked = false
            };


static bool ____fwupdate_diagnostic(void)
{
    return true;
    /*
    gpio_config_t io_conf;
    io_conf.intr_type    = GPIO_INTR_DISABLE;
    io_conf.mode         = GPIO_MODE_INPUT;
    io_conf.pin_bit_mask = (1ULL << CONFIG_EXAMPLE_GPIO_DIAGNOSTIC);
    io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io_conf.pull_up_en   = GPIO_PULLUP_ENABLE;
    gpio_config(&io_conf);

    ESP_LOGI(TAG, "Diagnostics (5 sec)...");
    vTaskDelay(5000 / portTICK_PERIOD_MS);

    bool diagnostic_is_ok = gpio_get_level(CONFIG_EXAMPLE_GPIO_DIAGNOSTIC);

    gpio_reset_pin(CONFIG_EXAMPLE_GPIO_DIAGNOSTIC);
    return diagnostic_is_ok;
    */
}


static void ____fwupdate_reset(void)
{
    //_fwupdate.configured_partition = esp_ota_get_boot_partition();
    //_fwupdate.running_partition = esp_ota_get_running_partition();
    //_fwupdate.update_partition = esp_ota_get_next_update_partition(NULL);
    _fwupdate.update_handle = 0;
    _fwupdate.size = 0;
    _fwupdate.image_header_was_checked = false;
}

void *ota_fwupdate_init(void)
{
    // TODO: split handling for firmware vs software if needed
    _fwupdate.configured_partition   = esp_ota_get_boot_partition();
    _fwupdate.running_partition      = esp_ota_get_running_partition();
    _fwupdate.update_partition       = esp_ota_get_next_update_partition(NULL);
    _fwupdate.update_handle          = 0;
    _fwupdate.size                   = 0;
    _fwupdate.image_header_was_checked = false;

    // Check OTA state of the running image
    esp_ota_img_states_t ota_state;
    if (_fwupdate.running_partition &&
        (esp_ota_get_state_partition(_fwupdate.running_partition, &ota_state) == ESP_OK))
    {
        if (ota_state == ESP_OTA_IMG_PENDING_VERIFY) {
            // Run device diagnostics before confirming the image
            bool diagnostic_ok = ____fwupdate_diagnostic();
            if (diagnostic_ok) {
                ESP_LOGI(TAG, "Diagnostics completed successfully; continuing execution.");
                esp_ota_mark_app_valid_cancel_rollback();
            } else {
                ESP_LOGE(TAG, "Diagnostics failed; rolling back to the previous version...");
                esp_ota_mark_app_invalid_rollback_and_reboot();
            }
        }
    }

    // Warn if configured boot partition differs from the running one
    if (_fwupdate.configured_partition != _fwupdate.running_partition) {
        if (_fwupdate.configured_partition && _fwupdate.running_partition) {
            ESP_LOGW(TAG,
                     "Configured OTA boot partition at offset 0x%08x, "
                     "but running from offset 0x%08x",
                     (unsigned int)_fwupdate.configured_partition->address,
                     (unsigned int)_fwupdate.running_partition->address);
        } else {
            ESP_LOGW(TAG, "Configured/running partition mismatch (one of them is NULL).");
        }
        ESP_LOGW(TAG,
                 "This can happen if OTA boot data or the preferred boot image became corrupted.");
    }

    // Log current running image info
    if (_fwupdate.running_partition) {
        esp_app_desc_t running_app_info;
        if (esp_ota_get_partition_description(_fwupdate.running_partition, &running_app_info) == ESP_OK) {
            ESP_LOGI(TAG, "Current running FW version: %s", running_app_info.version);
        }
        ESP_LOGI(TAG, "Running partition type %u subtype %u (offset 0x%08x)",
                 (unsigned int)_fwupdate.running_partition->type,
                 (unsigned int)_fwupdate.running_partition->subtype,
                 (unsigned int)_fwupdate.running_partition->address);
    }

    // Validate update partition
    if (_fwupdate.update_partition == NULL) {
        ESP_LOGW(TAG, "Update partition is NULL. Skipping firmware update.");
        return NULL;
    }

    ESP_LOGI(TAG, "Update partition type %u subtype %u (offset 0x%08x)",
             (unsigned int)_fwupdate.update_partition->type,
             (unsigned int)_fwupdate.update_partition->subtype,
             (unsigned int)_fwupdate.update_partition->address);

    return &_fwupdate;
}

//Don't call TBCMH API in the callback!
//return 1 on negotiate successful(next to F/W OTA), -1/ESP_FAIL on negotiate failure, 0/ESP_OK on already updated!
tbc_err_t ota_fwupdate_negotiate(void *context_xw,
                                 const char *current_fw_title,  const char *current_fw_version,
                                 const char *fw_title,          const char *fw_version, uint32_t fw_size,
                                 const char *fw_checksum,       const char *fw_checksum_algorithm,
                                 char *fw_error, int error_size)
{
    (void)context_xw; // unused

    // Log received attributes
    ESP_LOGI(TAG,
             "Receiving FW shared attributes: fw_title=%s, fw_version=%s, fw_size=%" PRIu32
             ", fw_checksum=%s, fw_checksum_algorithm=%s",
             fw_title ? fw_title : "(null)",
             fw_version ? fw_version : "(null)",
             fw_size,
             fw_checksum ? fw_checksum : "(null)",
             fw_checksum_algorithm ? fw_checksum_algorithm : "(null)");

    // Basic input validation
    if (!current_fw_title || !current_fw_version || !fw_title || !fw_version || !fw_error) {
        if (fw_error && error_size > 0) {
            snprintf(fw_error, error_size, "Invalid input (null pointer).");
        }
        return ESP_FAIL;
    }

    // Title must match
    if (strcmp(fw_title, current_fw_title) != 0) {
        ESP_LOGI(TAG, "New FW title (%s) is not equal to current FW title (%s)", fw_title, current_fw_title);
        snprintf(fw_error, error_size, "New FW title (%s) is not equal to current FW title (%s)",
                 fw_title, current_fw_title);
        return ESP_FAIL;
    }

    // Same version -> already updated
    if (strcmp(fw_version, current_fw_version) == 0) {
        ESP_LOGI(TAG, "New FW version (%s) equals current FW version (%s)", fw_version, current_fw_version);
        snprintf(fw_error, error_size, "FW is already up to date (%s).", fw_version);
        return ESP_OK; // MUST return ESP_OK when already updated
    }

    // Check size against update partition
    if (_fwupdate.update_partition) {
        if ((size_t)fw_size > _fwupdate.update_partition->size) {
            ESP_LOGI(TAG,
                     "New FW size (%" PRIu32 ") is larger than update partition size (%" PRIu32 ")",
                     fw_size, (uint32_t)_fwupdate.update_partition->size);
            snprintf(fw_error, error_size,
                     "New FW size (%" PRIu32 ") is larger than update partition size (%" PRIu32 ")",
                     fw_size, (uint32_t)_fwupdate.update_partition->size);
            return ESP_FAIL;
        }
    } else {
        ESP_LOGW(TAG, "Update partition is NULL; cannot proceed with FW OTA.");
        snprintf(fw_error, error_size, "Update partition is NULL.");
        return ESP_FAIL;
    }

    return 1; // proceed with FW OTA
}

//Don't call TBCMH API in the callback!
//return 0/ESP_OK on successful, -1/ESP_FAIL on failure
tbc_err_t ota_fwupdate_write(void *context_xw,
                             const void *fw_data, uint32_t data_read, /* uint32_t request_id, uint32_t chunk_id, */
                             char *fw_error, int error_size)
{
    (void)context_xw; // unused

    esp_err_t err;

    ESP_LOGI(TAG,
             "Receiving FW chunk: fw_data=%p, data_read=%" PRIu32,
             fw_data, data_read);

    if (data_read == 0) {
        // No payload in this call; continue OTA.
        return ESP_OK;
    }

    if (!_fwupdate.image_header_was_checked) {
        // Need enough bytes to contain the headers + app description.
        const size_t need = sizeof(esp_image_header_t)
                          + sizeof(esp_image_segment_header_t)
                          + sizeof(esp_app_desc_t);
        if (data_read < need) {
            ESP_LOGE(TAG, "Received packet too small: have=%" PRIu32 ", need=%zu",
                     data_read, need);
            if (fw_error && error_size > 0) {
                snprintf(fw_error, error_size, "Packet too small: have=%" PRIu32 ", need=%zu",
                         data_read, need);
            }
            return ESP_FAIL;
        }

        // Parse app description from the incoming buffer
        esp_app_desc_t new_app_info;
        const uint8_t *buf = (const uint8_t *)fw_data;
        memcpy(&new_app_info,
               &buf[sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t)],
               sizeof(new_app_info));
        ESP_LOGI(TAG, "New firmware version: %s", new_app_info.version);

        // Log running version (if available)
        esp_app_desc_t running_app_info;
        if (_fwupdate.running_partition &&
            esp_ota_get_partition_description(_fwupdate.running_partition, &running_app_info) == ESP_OK) {
            ESP_LOGI(TAG, "Running firmware version: %s", running_app_info.version);
        }

        // Log last invalid version (if any)
        const esp_partition_t *last_invalid_app = esp_ota_get_last_invalid_partition();
        if (last_invalid_app) {
            esp_app_desc_t invalid_app_info;
            if (esp_ota_get_partition_description(last_invalid_app, &invalid_app_info) == ESP_OK) {
                ESP_LOGI(TAG, "Last invalid firmware version: %s", invalid_app_info.version);

                // Reject if the new version matches the last invalid one
                if (memcmp(invalid_app_info.version, new_app_info.version,
                           sizeof(new_app_info.version)) == 0) {
                    ESP_LOGW(TAG, "New version equals the last invalid version; refusing to continue.");
                    if (fw_error && error_size > 0) {
                        snprintf(fw_error, error_size, "New version equals last invalid version: %s",
                                 invalid_app_info.version);
                    }
                    return ESP_FAIL;
                }
            }
        }

    #ifndef CONFIG_EXAMPLE_SKIP_VERSION_CHECK
        // Optional: stop if new version equals the current running version
        if (_fwupdate.running_partition &&
            esp_ota_get_partition_description(_fwupdate.running_partition, &running_app_info) == ESP_OK &&
            memcmp(new_app_info.version, running_app_info.version, sizeof(new_app_info.version)) == 0) {
            ESP_LOGW(TAG, "New version equals running version; skipping update.");
            if (fw_error && error_size > 0) {
                snprintf(fw_error, error_size, "New version equals running version: %s",
                         running_app_info.version);
            }
            return ESP_FAIL;
        }
    #endif

        // Begin OTA on the update partition
        if (_fwupdate.update_partition == NULL) {
            ESP_LOGE(TAG, "Update partition is NULL.");
            if (fw_error && error_size > 0) {
                snprintf(fw_error, error_size, "Update partition is NULL.");
            }
            return ESP_FAIL;
        }

        err = esp_ota_begin(_fwupdate.update_partition, OTA_WITH_SEQUENTIAL_WRITES, &_fwupdate.update_handle);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "esp_ota_begin failed (%s)", esp_err_to_name(err));
            if (fw_error && error_size > 0) {
                snprintf(fw_error, error_size, "esp_ota_begin failed (%s)", esp_err_to_name(err));
            }
            return ESP_FAIL;
        }
        _fwupdate.image_header_was_checked = true;
        ESP_LOGI(TAG, "esp_ota_begin succeeded");
    }

    // Write payload chunk
    err = esp_ota_write(_fwupdate.update_handle, fw_data, (size_t)data_read);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_write failed (%s)", esp_err_to_name(err));
        if (fw_error && error_size > 0) {
            snprintf(fw_error, error_size, "esp_ota_write failed (%s)", esp_err_to_name(err));
        }
        return ESP_FAIL;
    }

    _fwupdate.size += data_read;
    ESP_LOGD(TAG, "Written image length total=%u (+%" PRIu32 ")",
             (unsigned int)_fwupdate.size, data_read);

    return ESP_OK;
}


//Don't call TBCMH API in the callback!
//return 0/ESP_OK on successful, -1/ESP_FAIL on failure
tbc_err_t ota_fwupdate_end(void *context_xw,
                                char *fw_error, int error_size) //uint32_t request_id, uint32_t chunk_id,
{
    // TODO: division F/W or S/W !!!!
    ESP_LOGI(TAG, "F/W update success & end"); //: request_id=%d, chunk_id=%d", request_id, chunk_id

    esp_err_t err;
    err = esp_ota_end(_fwupdate.update_handle);
    if (err != ESP_OK) {
        if (err == ESP_ERR_OTA_VALIDATE_FAILED) {
            ESP_LOGE(TAG, "Image validation failed, image is corrupted");
            snprintf(fw_error, error_size, "Image validation failed, image is corrupted");
        } else {
            ESP_LOGE(TAG, "esp_ota_end failed (%s)!", esp_err_to_name(err));
            snprintf(fw_error, error_size, "esp_ota_end failed (%s)!", esp_err_to_name(err));
        }
        return ESP_FAIL;
    }

    err = esp_ota_set_boot_partition(_fwupdate.update_partition);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition failed (%s)!", esp_err_to_name(err));
        snprintf(fw_error, error_size, "esp_ota_set_boot_partition failed (%s)!", esp_err_to_name(err));
        return ESP_FAIL;
    }
    ____fwupdate_reset();

    //Prepare to restart system!
    //_my_fwupdate_request_reboot = true; // restart esp32 in mqtt_app_start()

    return ESP_OK;
}

//Don't call TBCMH API in the callback!
void ota_fwupdate_abort(void *context_xw)//,        uint32_t request_id, uint32_t chunk_id/*current chunk_id*/
{
    // TODO: division F/W or S/W !!!!
    ESP_LOGI(TAG, "F/W update failure & abort"); //: request_id=%" PRIx32 ", chunk_id=%" PRIx32 "", request_id, chunk_id

    if (_fwupdate.update_handle) {
        esp_ota_abort(_fwupdate.update_handle);
    }
    ____fwupdate_reset();
}

