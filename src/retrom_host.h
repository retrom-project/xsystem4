/* Copyright (C) 2026 Retrom Project
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <http://gnu.org/licenses/>.
 */

#ifndef XSYSTEM4_RETROM_HOST_H
#define XSYSTEM4_RETROM_HOST_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum retrom_dialog_kind {
	RETROM_DIALOG_INFO = 0,
	RETROM_DIALOG_OK_CANCEL = 1,
	RETROM_DIALOG_STOP_CONTINUE = 2,
	RETROM_DIALOG_ERROR = 3,
};

#ifdef __EMSCRIPTEN__

/* Lifecycle / pause / shutdown */
void retrom_set_paused(int paused);
void retrom_request_shutdown(void);
void retrom_remove_event_listeners(void);
bool retrom_is_paused(void);
bool retrom_is_shutting_down(void);
bool retrom_check_pause_or_shutdown(void);
void retrom_sleep_ms(int ms);
void retrom_notify_exit(int code);
void retrom_notify_size(int width, int height);
void retrom_notify_ready(void);

/* Frame counter */
void retrom_on_frame_presented(void);
uint32_t retrom_get_frame_count(void);

/* IME state (atomic, zero cross-thread proxy stall) */
void retrom_set_ime_compositing(int active);
bool retrom_is_ime_compositing(void);

/* Custom in-page dialogs (replaces all SDL_Show*MessageBox & window.alert/confirm/prompt) */
int retrom_show_dialog(enum retrom_dialog_kind kind, const char *title_utf8, const char *message_utf8);
void retrom_dialog_resolve(int result);

/* Screenshot capture on the WebGL2 pthread (works both running and paused) */
void retrom_host_request_screenshot(void);
int retrom_host_get_screenshot_status(void);
uint8_t *retrom_host_get_screenshot_ptr(void);
int retrom_host_get_screenshot_width(void);
int retrom_host_get_screenshot_height(void);
void retrom_host_free_screenshot(void);
void retrom_fulfill_screenshot_if_requested(void);
void retrom_capture_main_surface(uint8_t **out_rgba, int *out_w, int *out_h);

#endif /* __EMSCRIPTEN__ */

#ifdef __cplusplus
}
#endif

#endif /* XSYSTEM4_RETROM_HOST_H */
