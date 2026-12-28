# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The application hook (docs/application-sdk/).

APP_DIR ?=

ifneq ($(strip $(APP_DIR)),)
APP_ABS := $(abspath $(APP_DIR))
ifeq ($(wildcard $(APP_ABS)/app.mk),)
$(error APP_DIR=$(APP_DIR) has no app.mk -- an application directory sets APP_NAME and APP_SRCS there)
endif
APP_NAME   :=
APP_SRCS   :=
APP_CFLAGS :=
APP_COMMANDS :=
include $(APP_ABS)/app.mk

# The name becomes a directory and a binary name, so it is held to a shape no path or shell can misread.
ifneq ($(shell printf '%s' '$(APP_NAME)' | grep -Eqx '[a-z0-9][a-z0-9-]{0,14}' && echo ok),ok)
$(error $(APP_DIR)/app.mk: APP_NAME "$(APP_NAME)" must be [a-z0-9][a-z0-9-]*, at most 15 characters)
endif
ifeq ($(strip $(APP_SRCS)),)
$(error $(APP_DIR)/app.mk: APP_SRCS is empty -- name the application's .c files, relative to its directory)
endif
# Relative and inside the directory, or the object path would leave the build directory with it. A filter pattern honours only its first %, so a ".." component anywhere is found by searching each entry with a "/" in front.
APP_SRCS_ESCAPE := $(strip $(filter /%,$(APP_SRCS)) $(foreach s,$(APP_SRCS),$(if $(findstring /../,/$(s)),$(s))))
ifneq ($(APP_SRCS_ESCAPE),)
$(error $(APP_DIR)/app.mk: APP_SRCS must be relative paths inside the application directory: $(APP_SRCS_ESCAPE))
endif
ifneq ($(filter-out %.c,$(APP_SRCS)),)
$(error $(APP_DIR)/app.mk: APP_SRCS lists files that are not .c: $(filter-out %.c,$(APP_SRCS)))
endif
APP_MISSING := $(filter-out $(wildcard $(addprefix $(APP_ABS)/,$(APP_SRCS))),$(addprefix $(APP_ABS)/,$(APP_SRCS)))
ifneq ($(APP_MISSING),)
$(error $(APP_DIR)/app.mk: APP_SRCS names files that do not exist: $(APP_MISSING))
endif

# APP_COMMANDS := yes: the application defines tfw_app_command (APP_CMD, 0x07);
# otherwise the stand-in answers TFW_ERR_UNSUPPORTED for it. Getting it wrong
# fails the link: a hook with the knob unset is a duplicate definition, the
# knob set with no hook an undefined one.
ifneq ($(filter-out yes,$(strip $(APP_COMMANDS))),)
$(error $(APP_DIR)/app.mk: APP_COMMANDS "$(APP_COMMANDS)" must be yes or unset)
endif
APP_CMD_SRCS     := $(if $(filter yes,$(strip $(APP_COMMANDS))),,src/core/app_cmd_none.c)

APP_SUFFIX       := -app-$(APP_NAME)
APP_RUNNER_SRCS  := src/core/app_runner.c $(APP_CMD_SRCS)

# The image's path does not change with APP_COMMANDS, and a source dropped from
# a link (or an older one put back) never makes make relink: so every link of
# an application image depends on a stamp holding the selection, rewritten only
# when it changes. mk/host.mk and mk/firmware.mk name the stamp files, as the
# build directories are not known yet here.
APP_CONFIG_TEXT  = APP_COMMANDS=$(strip $(APP_COMMANDS)) RUNNER=$(strip $(APP_RUNNER_SRCS))
define APP_CONFIG_STAMP
@mkdir -p $(dir $@)
@t=$$(mktemp $@.XXXXXX) && printf '%s\n' '$(APP_CONFIG_TEXT)' > "$$t" && \
 if cmp -s "$$t" $@; then rm -f "$$t"; else mv -f "$$t" $@; fi
endef

APP_DEFS         := -DTFW_FEATURE_APP=1
# After the CURDIR map, so it is the one that applies to an application inside this checkout too: the image does not record where the application was built.
APP_PREFIX_MAP   := -ffile-prefix-map=$(APP_ABS)=app
else
APP_ABS          :=
APP_NAME         :=
APP_SRCS         :=
APP_CFLAGS       :=
APP_COMMANDS     :=
APP_CMD_SRCS     :=
APP_SUFFIX       :=
APP_RUNNER_SRCS  := src/core/app_runner_none.c
APP_DEFS         :=
APP_PREFIX_MAP   :=
endif

# The project's warning set, applied to an application as to the firmware: it is linked into the same image and measured with it.
APP_WARN_CFLAGS := -Wall -Wextra -Werror -Wconversion -Wshadow \
                   -Wpointer-arith -Wcast-qual -Wstrict-prototypes

## app-sdk-check: build the example application, and the example as the last release published it, from outside the tree and run each on tfwsim
# APP_SDK_RELEASES: the snapshots under test/app/release-<tag>/, each test/app/example at a release tag, byte for byte,
# with the tag in RELEASE (test/app/release-*/README.md says how one is renewed). They are built before the current
# example, and a snapshot that does not build is never edited: the application interface broke for that release.
APP_SDK_RELEASES ?= $(patsubst %/RELEASE,%,$(wildcard test/app/release-*/RELEASE))
app-sdk-check:
	@rels='$(strip $(APP_SDK_RELEASES))'; \
	[ -n "$$rels" ] || { echo "app-sdk-check: no release snapshot test/app/release-<tag>/ with a RELEASE file to build"; exit 1; }; \
	for r in $$rels; do \
	  tag=$$(cat "$$r/RELEASE" 2>/dev/null); \
	  [ -n "$$tag" ] || { echo "app-sdk-check: $$r records no release tag in $$r/RELEASE"; exit 1; }; \
	  [ -s "$$r/app.mk" ] || { echo "app-sdk-check: the snapshot of $$tag in $$r has no app.mk, or an empty one"; exit 1; }; \
	  srcs=$$(ls "$$r"/*.c 2>/dev/null); [ -n "$$srcs" ] || { echo "app-sdk-check: the snapshot of $$tag in $$r has no .c file"; exit 1; }; \
	  for c in $$srcs; do [ -s "$$c" ] || { echo "app-sdk-check: the snapshot of $$tag has an empty $$c"; exit 1; }; done; \
	done; \
	for r in $$rels; do \
	  tag=$$(cat "$$r/RELEASE"); \
	  $(MAKE) --no-print-directory app-sdk-build APP_SDK_SRC="$$r" APP_SDK_WHAT="the example of $$tag" || \
	    { echo "app-sdk-check: the example as release $$tag published it ($$r) no longer builds and runs on this tree:"; \
	      echo "  the application interface broke for applications written for $$tag. Never edit $$r to make it pass."; exit 1; }; \
	done; \
	$(MAKE) --no-print-directory app-sdk-build APP_SDK_SRC=test/app/example APP_SDK_WHAT="the example" || exit 1; \
	echo "app-sdk-check: the example, and the example of $$(for r in $$rels; do cat "$$r/RELEASE"; done | paste -sd, -), build out of tree and run"

# One application directory of app-sdk-check (APP_SDK_SRC), copied out of the tree, built into tfwsim and run.
app-sdk-build:
	@t=$$(mktemp -d) && trap 'rm -rf "$$t"' EXIT && \
	cp -a $(APP_SDK_SRC)/. "$$t/" && \
	d=$$($(MAKE) --no-print-directory -s app-obj-dirs APP_DIR="$$t") && \
	rm -rf $$d && trap 'rm -rf "$$t" '"$$d" EXIT && \
	$(MAKE) --no-print-directory tfwsim APP_DIR="$$t" > "$$t.log" 2>&1 || \
	  { cat "$$t.log" 2>/dev/null; rm -f "$$t.log"; echo "app-sdk-check: $(APP_SDK_WHAT) did not build from $$t"; exit 1; }; \
	rm -f "$$t.log"; \
	name=$$(sed -n 's/^APP_NAME *:*= *//p' $(APP_SDK_SRC)/app.mk); \
	./$(HOST_DIR)/tfwsim-app-$$name < /dev/null > /dev/null || \
	  { echo "app-sdk-check: tfwsim-app-$$name, $(APP_SDK_WHAT), did not exit cleanly"; exit 1; }

## tfwsim-app-example: build the software- and element-tier simulators with the example application linked
tfwsim-app-example:
	@$(MAKE) --no-print-directory tfwsim APP_DIR=test/app/example
	@$(MAKE) --no-print-directory tfwsim-atecc608a APP_DIR=test/app/example

## app-firmware-check: build the example application's firmware image for BOARD from outside the tree
APP_OWN_SYMBOLS := tfw_app_(descriptor|init|run|shutdown|before_update|after_update|evidence)
APP_SYMBOLS     := python3 scripts/app_symbols.py
app-firmware-check:
	@t=$(abspath $(BUILD_DIR))/app-firmware-check/$(BOARD) && rm -rf "$$t" && mkdir -p "$$t" && \
	cp -a test/app/example/. "$$t/" && \
	d=$$($(MAKE) --no-print-directory -s app-obj-dirs APP_DIR="$$t" BOARD=$(BOARD)) && \
	rm -rf $$d && trap 'rm -rf "$$t" '"$$d" EXIT && \
	$(MAKE) --no-print-directory $(if $(filter esp32,$(ARCH)),esp32-build,firmware) APP_DIR="$$t" BOARD=$(BOARD) && \
	img=$$($(MAKE) --no-print-directory -s app-image APP_DIR="$$t" BOARD=$(BOARD)) && \
	$(if $(filter esp32,$(ARCH)),$(APP_SYMBOLS) "$$img" '$(APP_OWN_SYMBOLS)' > /dev/null,$(ARCH_NM) "$$img" | grep -Eq ' $(APP_OWN_SYMBOLS)(\.|$$)') || \
	  { echo "app-firmware-check: $$img holds none of the application's symbols"; exit 1; }; \
	echo "app-firmware-check: $(BOARD)'s image holds the example application"

# The directories an application's objects are built in, for the two checks above.
app-obj-dirs:
	@$(if $(and $(FW_DIR),$(HOST_DIR),$(APP_NAME)),,$(error app-obj-dirs: FW_DIR, HOST_DIR or APP_NAME is empty))
	@echo $(FW_DIR)/app $(APP_HOST_DIR) $(APP_HOST_ELEMENT_DIR)

# The file app-firmware-check looks in for the application: the ELF, or on an ESP32 board the ELF ESP-IDF writes ($(ESP_OUT)/idf/trusted-firmware.elf).
app-image:
	@echo $(if $(filter esp32,$(ARCH)),$(ESP_OUT)/idf/trusted-firmware.elf,$(TARGET).elf)

## app-firmware-check-selftest: the ESP32 image check counts only symbols the linked image keeps
app-firmware-check-selftest:
	@t=$$(mktemp -d) && trap 'rm -rf "$$t"' EXIT && \
	$(CC) $(HOST_CFLAGS) -ffunction-sections -fdata-sections -c test/app/example/example.c -o "$$t/example.o" && \
	printf 'int main(void) { return 0; }\n' > "$$t/main.c" && \
	$(CC) $(HOST_CFLAGS) -c "$$t/main.c" -o "$$t/main.o" && \
	$(CC) "$$t/main.o" "$$t/example.o" -Wl,--gc-sections -Wl,-Map="$$t/gone.map" -o "$$t/gone.elf" && \
	grep -q '\.text\.tfw_app_' "$$t/gone.map" || \
	  { echo "selftest: the discarded example's map names no .text.tfw_app_ section"; exit 1; }; \
	if $(APP_SYMBOLS) "$$t/gone.elf" '$(APP_OWN_SYMBOLS)'; then \
	  echo "selftest: app_symbols.py counted a discarded application"; exit 1; fi; \
	$(CC) "$$t/main.o" "$$t/example.o" -Wl,--gc-sections -Wl,--undefined=tfw_app_init \
	  -Wl,--unresolved-symbols=ignore-all -o "$$t/kept.elf" && \
	$(APP_SYMBOLS) "$$t/kept.elf" '$(APP_OWN_SYMBOLS)' > /dev/null || \
	  { echo "selftest: app_symbols.py missed the kept application"; exit 1; }; \
	echo "app-firmware-check-selftest: a discarded application is refused, a kept one found"

## app-header-check: every public header compiles on its own against every board, under each flag set an application is built with
# The sets are the builds' own variables, read in a make run per board (BOARD set to it): fw = mk/firmware.mk's
# APP_FW_CFLAGS, host (HOST_BOARD, the one board host builds take) = mk/host.mk's APP_HOST_BASE_CFLAGS, esp (ESP32 boards) = mk/arch/esp32-targets.mk's ESP_APP_CFLAGS plus the
# directories mk/arch/esp32/main/CMakeLists.txt gives the tfw_app library, read from it. Machine, code-generation,
# optimisation and debug flags are dropped, so the host's gcc parses every board's set; the board header define is put back quoted.
APP_HEADER_ROOT     ?= .
APP_HEADER_HOSTCC_OUT := -m% -f% -O% -g -g% -specs=% --specs=% -DTFW_BOARD_HEADER=%
APP_HEADER_SYNTAX    = -DTFW_BOARD_HEADER='"board_profile.h"' -fsyntax-only
APP_HEADER_SETS      = fw $(if $(filter $(HOST_BOARD),$(BOARD)),host) $(if $(filter esp32,$(ARCH)),esp)
APP_HEADER_CFLAGS_fw   = $(filter-out $(APP_HEADER_HOSTCC_OUT),$(APP_FW_CFLAGS)) $(APP_HEADER_SYNTAX)
APP_HEADER_CFLAGS_host = $(filter-out $(APP_HEADER_HOSTCC_OUT),$(APP_HOST_BASE_CFLAGS)) $(APP_HEADER_SYNTAX)
APP_HEADER_CFLAGS_esp  = $(filter-out $(APP_HEADER_HOSTCC_OUT),$(ESP_APP_CFLAGS)) $(APP_HEADER_ESP_DIRS) $(APP_HEADER_SYNTAX)
APP_HEADER_ESP_DIRS    = $(subst $${TFW_ROOT}/,-I,$(subst $${TFW_BOARD_DIR},-I$(BOARD_DIR),$(shell \
  sed -n '/target_include_directories(tfw_app /,/)/{s/.*(tfw_app PRIVATE//;s/[")]//g;p;}' mk/arch/esp32/main/CMakeLists.txt)))
APP_HEADER_VAR_fw    := APP_FW_CFLAGS
APP_HEADER_VAR_host  := APP_HOST_BASE_CFLAGS
APP_HEADER_VAR_esp   := ESP_APP_CFLAGS
# The private headers no set may reach: the runner's, by the two paths an -Isrc or an -I. would open, and every header
# of a HAL directory (the host's is test/mock) but hal_types.h, by its bare name. The probe asks __has_include, with no
# system directory, so a header that is reached but does not compile on its own is still found.
APP_HEADER_PRIVATE  := core/app_runner.h src/core/app_runner.h
APP_HEADER_HAL       = find src/hal test/mock -maxdepth 3 -name '*.h' ! -name hal_types.h
app-header-check:
	@cd $(APP_HEADER_ROOT) && hdrs=$$(ls include/tfw/*.h 2>/dev/null); boards=$$(ls -d boards/*/ 2>/dev/null); \
	[ -n "$$hdrs" ] && [ -n "$$boards" ] || \
	  { echo "app-header-check: no include/tfw/*.h or no boards/*/ under $(APP_HEADER_ROOT)"; exit 1; }; \
	cd $(CURDIR) && fail=0; units=0; \
	for b in $$boards; do b=$${b%/}; b=$${b#boards/}; \
	  out=$$($(MAKE) --no-print-directory -s app-header-board BOARD=$$b 2>&1) || fail=1; \
	  printf '%s\n' "$$out" | grep -v '^app-header-units ' || true; \
	  n=$$(printf '%s\n' "$$out" | sed -n 's/^app-header-units //p'); units=$$((units + $${n:-0})); \
	done; \
	[ $$fail -eq 0 ] || exit 1; \
	echo "app-header-check: $$(printf '%s\n' $$hdrs | wc -l) headers compile on their own against $$(printf '%s\n' $$boards | wc -l) boards under each of their flag sets ($$units units)"

# One board of app-header-check, run with BOARD set to it.
app-header-board:
	@cd $(APP_HEADER_ROOT) && t=$$(mktemp -d) && trap 'rm -rf "$$t"' EXIT && \
	hdrs=$$(ls include/tfw/*.h); b=$(BOARD_DIR); fail=0; n=0; \
	mkdir -p "$$t/plant/tfw" && \
	printf '#ifndef TFW_PLANT_H\n#define TFW_PLANT_H\nuint8_t tfw_plant(void);\n#endif\n' > "$$t/plant/tfw/plant.h" && \
	printf '#include "tfw/plant.h"\n' > "$$t/plant.c" && \
	hal=$$($(APP_HEADER_HAL)) && [ -n "$$hal" ] || { echo "app-header-check: no HAL header to probe for"; exit 1; }; \
	for inc in $(APP_HEADER_PRIVATE) $$(printf '%s\n' "$$hal" | sed 's|.*/||' | sort -u); do \
	  printf '#if __has_include("%s")\n#error reached %s\n#endif\n' "$$inc" "$$inc"; done > "$$t/private.c" && \
	$(foreach s,$(APP_HEADER_SETS),\
	if $(CC) $(APP_HEADER_CFLAGS_$(s)) -I"$$t/plant" "$$t/plant.c" > /dev/null 2>&1; then \
	  echo "app-header-check: a header that needs <stdint.h> included before it was accepted against $$b with the $(s) flags"; fail=1; fi; \
	$(CC) $(APP_HEADER_CFLAGS_$(s)) -nostdinc "$$t/private.c" > "$$t/private.log" 2>&1 || { fail=1; \
	  sed -n 's/.*error: .*reached \(.*\)/\1/p' "$$t/private.log" | while read -r inc; do \
	    echo "app-header-check: an application reached $$inc against $$b with the $(s) flags ($(APP_HEADER_VAR_$(s)))"; done; \
	  grep -q 'error: .*reached ' "$$t/private.log" || head -n 5 "$$t/private.log"; }; \
	for h in $$hdrs; do \
	  i=$${h#include/}; n=$$((n + 1)); \
	  printf '#include "%s"\n#include "%s"\n' "$$i" "$$i" > "$$t/h.c"; \
	  $(CC) $(APP_HEADER_CFLAGS_$(s)) "$$t/h.c" > "$$t/h.log" 2>&1 || \
	    { echo "app-header-check: $$i does not compile on its own against $$b with the $(s) flags ($(APP_HEADER_VAR_$(s)))"; head -n 5 "$$t/h.log"; fail=1; }; \
	done; ) \
	echo "app-header-units $$n"; exit $$fail

# The flag sets app-header-board compiles with for BOARD, one "<set>: <flags>" line each.
app-header-sets:
	@$(foreach s,$(APP_HEADER_SETS),printf '%s\n' '$(s): $(subst ','\'',$(APP_HEADER_CFLAGS_$(s)))';)

## app-header-check-selftest: the header gate rejects a header that is not self-contained, and one that reaches src/ or a HAL directory under any flag set
APP_HEADER_ESP_BOARD := esp32-qemu
app-header-check-selftest:
	@t=$$(mktemp -d) && trap 'rm -rf "$$t"' EXIT && \
	mkdir -p "$$t/boards" "$$t/test" "$$t/src/core" && cp -a include "$$t/" && cp -a test/mock "$$t/test/" && \
	cp -a boards/$(HOST_BOARD) boards/$(APP_HEADER_ESP_BOARD) "$$t/boards/" && cp -a src/hal "$$t/src/" && \
	printf '#ifndef TFW_PLANT_PRIVATE_H\n#define TFW_PLANT_PRIVATE_H\n#include <stdint.h>\nuint8_t tfw_plant_private(void);\n#endif\n' \
	  > "$$t/src/core/tfw_plant_private.h" && \
	out=$$($(MAKE) --no-print-directory app-header-check APP_HEADER_ROOT="$$t" 2>&1) || \
	  { echo "selftest: the unplanted copy was rejected"; printf '%s\n' "$$out"; exit 1; }; \
	for inc in core/tfw_plant_private.h src/core/tfw_plant_private.h tfw_plant_private.h; do \
	  printf '#ifndef TFW_REACH_H\n#define TFW_REACH_H\n#include "%s"\n#endif\n' "$$inc" > "$$t/include/tfw/reach.h"; \
	  if out=$$($(MAKE) --no-print-directory app-header-check APP_HEADER_ROOT="$$t" 2>&1); then \
	    echo "selftest: the gate passed tfw/reach.h, which includes the private $$inc"; exit 1; fi; \
	  for want in 'boards/$(HOST_BOARD) with the fw' 'boards/$(HOST_BOARD) with the host' \
	              'boards/$(APP_HEADER_ESP_BOARD) with the fw' \
	              'boards/$(APP_HEADER_ESP_BOARD) with the esp'; do \
	    case "$$out" in *"tfw/reach.h does not compile on its own against $$want flags"*) ;; \
	      *) echo "selftest: tfw/reach.h including $$inc was not refused against $$want flags"; printf '%s\n' "$$out"; exit 1 ;; esac; \
	  done; \
	done; \
	rm -f "$$t/include/tfw/reach.h" && \
	for inc in cm_regs.h hal_early.h hal_esp32.h; do \
	  for d in "$$t"/src/hal/*/app "$$t/test/mock/app"; do printf '#error private\n' > "$$d/$$inc"; done; done && \
	if out=$$($(MAKE) --no-print-directory app-header-check APP_HEADER_ROOT="$$t" 2>&1); then \
	  echo "selftest: the gate passed a private header on the application's include path"; exit 1; fi; \
	for inc in cm_regs.h hal_early.h hal_esp32.h; do \
	  for want in 'boards/$(HOST_BOARD) with the fw' 'boards/$(HOST_BOARD) with the host' \
	              'boards/$(APP_HEADER_ESP_BOARD) with the fw' \
	              'boards/$(APP_HEADER_ESP_BOARD) with the esp'; do \
	    case "$$out" in *"an application reached $$inc against $$want flags"*) ;; \
	      *) echo "selftest: $$inc on the include path was not refused against $$want flags"; printf '%s\n' "$$out"; exit 1 ;; esac; \
	  done; \
	done; \
	rm -f "$$t"/src/hal/*/app/cm_regs.h "$$t"/src/hal/*/app/hal_early.h "$$t"/src/hal/*/app/hal_esp32.h \
	  "$$t/test/mock/app/cm_regs.h" "$$t/test/mock/app/hal_early.h" "$$t/test/mock/app/hal_esp32.h" && \
	printf '#ifndef TFW_LEAN_H\n#define TFW_LEAN_H\nsize_t tfw_lean(void);\n#endif\n' > "$$t/include/tfw/lean.h" && \
	if out=$$($(MAKE) --no-print-directory app-header-check APP_HEADER_ROOT="$$t" 2>&1); then \
	  echo "selftest: the gate passed tfw/lean.h, which needs <stddef.h>"; exit 1; fi; \
	case "$$out" in *'tfw/lean.h does not compile on its own'*) ;; \
	  *) echo "selftest: the failure did not name tfw/lean.h"; printf '%s\n' "$$out"; exit 1 ;; esac; \
	echo "app-header-check rejects a header that is not self-contained, and one that includes a private header under src/, under each flag set, and names it"

## app-link-check: one application per image, and the runner the only caller of its hooks
APP_LINK_SRC  ?= src
APP_HOOK_ERE  := (^|[^[:alnum:]_])tfw_app_(init|run|shutdown|before_update|after_update|evidence|command|descriptor)([^[:alnum:]_]|$$)
APP_UNCOMMENT  = $(CC) -fpreprocessed -dD -E -P -x c
app-link-check:
	@t=$$(mktemp -d) && trap 'rm -rf "$$t"' EXIT && \
	$(CC) $(HOST_CFLAGS) -c test/app/example/example.c -o "$$t/example.o" && \
	$(CC) $(HOST_CFLAGS) -c test/mock/app_mock.c -o "$$t/mock.o" && \
	$(CC) -r -nostdlib "$$t/example.o" -o "$$t/one.o" || \
	  { echo "app-link-check: the example application alone did not link"; exit 1; }; \
	if $(CC) -r -nostdlib "$$t/example.o" "$$t/mock.o" -o "$$t/two.o" > "$$t/two.log" 2>&1; then \
	  echo "app-link-check: two applications linked into one image"; exit 1; fi; \
	grep -q 'multiple definition of .tfw_app_' "$$t/two.log" || \
	  { echo "app-link-check: the second application's link failed, but not on a tfw_app_ hook"; head -n 5 "$$t/two.log"; exit 1; }; \
	files=$$(find $(APP_LINK_SRC) -type f \( -name '*.c' -o -name '*.h' -o -name '*.def' \) | sort); \
	[ -n "$$files" ] || { echo "app-link-check: no source under $(APP_LINK_SRC)"; exit 1; }; \
	callers=; runner=no; \
	for f in $$files; do \
	  $(APP_UNCOMMENT) "$$f" > "$$t/code" 2> "$$t/cpp.log" || \
	    { echo "app-link-check: the preprocessor cannot strip the comments of $$f"; head -n 5 "$$t/cpp.log"; exit 1; }; \
	  [ "$$f" != '$(APP_LINK_SRC)/core/app_cmd_none.c' ] || continue; \
	  grep -qE '$(APP_HOOK_ERE)' "$$t/code" || continue; \
	  if [ "$$f" = '$(APP_LINK_SRC)/core/app_runner.c' ]; then runner=yes; else callers="$$callers $$f"; fi; \
	done; \
	[ -z "$$callers" ] || { echo "app-link-check: a hook is named outside $(APP_LINK_SRC)/core/app_runner.c:"; \
	  printf '  %s\n' $$callers; exit 1; }; \
	[ "$$runner" = yes ] || \
	  { echo "app-link-check: $(APP_LINK_SRC)/core/app_runner.c names no hook -- the pattern is broken"; exit 1; }; \
	echo "app-link-check: a second application does not link, and only core/app_runner.c of $$(printf '%s\n' $$files | wc -l) files names a hook"

## app-link-check-selftest: the link gate rejects a hook called outside the runner, and names the file
app-link-check-selftest:
	@t=$$(mktemp -d) && trap 'rm -rf "$$t"' EXIT && cp -a src "$$t/" && cp "$$t/src/main.c" "$$t/main.c" && \
	$(MAKE) --no-print-directory app-link-check APP_LINK_SRC="$$t/src" > /dev/null || \
	  { echo "selftest: the unplanted copy was rejected"; exit 1; }; \
	for c in '(void)tfw_app_init();' '(void)tfw_app_init\n();' '(void)(tfw_app_init)();'; do \
	  cp "$$t/main.c" "$$t/src/main.c" && \
	  printf "\nvoid tfw_plant(void);\nvoid tfw_plant(void) { $$c }\n" >> "$$t/src/main.c" && \
	  if out=$$($(MAKE) --no-print-directory app-link-check APP_LINK_SRC="$$t/src" 2>&1); then \
	    echo "selftest: the gate passed '$$c' in main.c"; exit 1; fi; \
	  case "$$out" in *"$$t/src/main.c"*) ;; \
	    *) echo "selftest: the failure on '$$c' did not name main.c"; printf '%s\n' "$$out"; exit 1 ;; esac; \
	done; \
	echo "app-link-check rejects a hook called outside the runner, on one line, split or parenthesised, and names the file"

host-test: app-header-check app-link-check
security: app-header-check-selftest app-link-check-selftest app-firmware-check-selftest

.PHONY: app-sdk-check app-sdk-build app-firmware-check app-obj-dirs app-image tfwsim-app-example app-header-check app-header-board app-header-sets app-header-check-selftest \
        app-link-check app-link-check-selftest app-firmware-check-selftest
