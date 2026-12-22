# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: CC0-1.0
idf_component_register(
	SRCS "main.c" "../src/take.c" "../src/city.c" "../src/sand.c" "../src/glow.c"
	PRIV_REQUIRES esp_app_format esp_timer fatfs nvs_flash badge-bsp tpk_display tpk_audio tpk_sdlog tpk_crashlog
	INCLUDE_DIRS "."
	EMBED_FILES "../sound/take.ima"
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-misleading-indentation)
set_source_files_properties("../src/take.c" "../src/city.c" "../src/sand.c" "../src/glow.c" PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math;-fno-finite-math-only")
