# The PS3 packages, with PSL1GHT's rules. Run by ps3/build.sh inside sb-ps3dev-sdl, in a folder outside the repository.
#   make -f <repo>/ps3/Makefile APP=probe pkg PKGFILES=<folder with USRDIR>
ifeq ($(strip $(PSL1GHT)),)
$(error "set PSL1GHT")
endif
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
REPO := $(abspath $(ROOT)/..)
APP  ?= app
APPID := RMBR00001
comma := ,
# The name that players see has one place, also for the package.
NAME := $(shell sed -n 's/^inline constexpr char appName\[\] = "\(.*\)";$$/\1/p' $(REPO)/core/include/rb/name.hpp)
ifeq ($(strip $(NAME)),)
$(error "no appName in core/include/rb/name.hpp")
endif

ifeq ($(APP),probe)
SRCS := $(REPO)/core/source/http.cpp $(REPO)/core/source/url.cpp $(ROOT)/source/probe.cpp $(REPO)/shared/ps3/rsxutil.cpp
TARGET := RomMBridgeProbe
TITLE  := $(NAME) Probe
else ifneq ($(filter $(APP),app test speed),)
SRCS := $(wildcard $(REPO)/core/source/*.cpp) \
        $(addprefix $(ROOT)/source/,covers.cpp disk_ps3.cpp files_ps3.cpp input.cpp layout.cpp lookup_ps3.cpp main.cpp shell.cpp startup_mark.cpp) \
        $(addprefix $(REPO)/shared/,ps3/rsxutil.cpp ps3/keyboard.cpp ui/ps/bar_glyph.cpp ui/ps/gfx_sdl.cpp \
            ui/ps/keyboard_text.cpp ui/ps/texture_pixels.cpp ui/sbui/nav.cpp ui/sbui/qr.cpp ui/sbui/widgets.cpp \
            qrcodegen/qrcodegen.c)
TARGET := RomMBridge
TITLE  := $(NAME)
UILIBS := -lSDL2 -laudio
# The probe has the console's own lookup, because it measures that.
WRAPS  := -Wl,--wrap=gethostbyname
ifeq ($(APP),test)
# The same app with an id of its own, so it can be installed next to the other and has its own data folder.
APPID  := RMBR00002
TARGET := RomMBridgeTest
TITLE  := $(NAME) Test
endif
ifeq ($(APP),speed)
# The speed test. It takes the place of the test app, because it signs in with that one's account.
APPID  := RMBR00002
TARGET := RomMBridgeSpeed
TITLE  := $(NAME) Test
DEFINES := -DRB_SPEED_TEST
# speed_ps3.cpp includes main.cpp.
SRCS   := $(filter-out %/main.cpp,$(SRCS)) $(addprefix $(ROOT)/source/,speed.cpp speed_ps3.cpp speed_wraps.cpp)
WRAPS  += $(addprefix -Wl$(comma)--wrap=,_ZN4disk5writeEiPKcm _ZN4disk4syncEi curl_multi_wait poll connect setsockopt \
            mbedtls_net_recv mbedtls_cipher_auth_decrypt_ext mbedtls_ssl_read mbedtls_ssl_conf_ciphersuites)
endif
else
$(error "APP must be app, test, speed or probe")
endif
# For all of them: without it a server that goes silent holds a thread for ever.
SRCS += $(REPO)/shared/ps3/socket_flags.c
# With the APP, because the id is compiled in.
objname = $(APP)__$(subst /,__,$(patsubst $(REPO)/%,%.o,$(basename $(1))))
OFILES := $(foreach f,$(SRCS),$(call objname,$(f)))

# Before the rules, which read these.
CONTENTID := UP0001-$(APPID)_00-0000000000000000
SFOXML    := $(ROOT)/sfo.xml
ICON0     := $(ROOT)/pkgfiles/ICON0.PNG
BUILDDIR  := $(CURDIR)
include $(PSL1GHT)/ppu_rules

# The SDK and copied code are system headers, so only our own code has to be free of warnings.
SYSTEM   := -isystem $(PORTLIBS)/include -isystem $(PSL1GHT)/ppu/include -isystem $(PSL1GHT)/ppu/include/simdmath \
            $(addprefix -isystem $(REPO)/shared/,ps3 stb ui qrcodegen)
WARNINGS := -Wall -Wextra -Werror
CXXFLAGS := -O2 -std=gnu++23 -mcpu=cell $(MACHDEP) -D_GLIBCXX11_USE_C99_STDIO -DRB_APP_ID=\"$(APPID)\" $(DEFINES) $(SYSTEM) \
            -I$(REPO)/core/include -ffile-prefix-map=$(REPO)/= -include $(REPO)/shared/ps3/compat.hpp
LDFLAGS  := $(MACHDEP) -Wl,--wrap=fcntl $(WRAPS) -Wl,--gc-sections -Wl,-Map,$(TARGET).map
# MBEDTLS: the folder with the optimized mbedTLS that ps3/build.sh makes. It must come first. The helper check doesn't link.
LIBPATHS := $(MBEDTLS:%=-L%) -L$(PORTLIBS)/lib $(LIBPSL1GHT_LIB)
LIBS     := $(UILIBS) -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -ljson-c -lz -lnetctl -lnet -lrsx -lgcm_sys -lio -lsysutil -lsysfs \
            -lsysmodule -lrt -llv2 -lm
LD       := $(CXX)

# What the menu helper will use. The console's menu process has no exceptions. Run by ps3/check-helper.sh.
HELPER := account batch check cue lease md5 places queue queue_file sha1 url zip
.PHONY: helper
helper: $(HELPER:%=helper__%.o)
helper__%.o: $(REPO)/core/source/%.cpp
	$(CXX) $(CXXFLAGS) -fno-exceptions $(WARNINGS) -c $< -o $@

.PHONY: pkg
pkg: $(TARGET).pkg
define cxx_rule
$(call objname,$(1)): $(1)
	$$(CXX) -MMD -MP -MF $$(@:.o=.d) $$(CXXFLAGS) $(if $(filter $(REPO)/shared/%,$(1)),-w,$(WARNINGS)) -c $$< -o $$@
endef
define c_rule
$(call objname,$(1)): $(1)
	$$(CC) -O2 -mcpu=cell $$(MACHDEP) -isystem $(PSL1GHT)/ppu/include -ffile-prefix-map=$(REPO)/= -w -c $$< -o $$@
endef
$(foreach f,$(filter %.cpp,$(SRCS)),$(eval $(call cxx_rule,$(f))))
$(foreach f,$(filter %.c,$(SRCS)),$(eval $(call c_rule,$(f))))
$(TARGET).elf: $(OFILES)
ifneq ($(filter pkg,$(MAKECMDGOALS)),)
ifeq ($(MBEDTLS),)
$(error set MBEDTLS, as ps3/build.sh does)
endif
endif
-include $(OFILES:.o=.d)
