# Copyright 2025 The ChromiumOS Authors
# Use of this source code is governed by a
# BSD-style license that can be found in the LICENSE file.

zephyr_library_sources("src/backlight.c")
zephyr_library_sources("src/base_detect.c")
zephyr_library_sources("src/board_config.c")
zephyr_library_sources("src/pen_control.c")
zephyr_library_sources("src/thermal.c")

zephyr_library_sources_ifdef(CONFIG_BATTERY_AUTH "src/batt_auth.c")
