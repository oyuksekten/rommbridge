# The PS3 packages, with PSL1GHT's rules. Run by ps3/build.sh inside sb-ps3dev-sdl, in a folder outside the repository.
#   make -f <repo>/ps3/Makefile APP=probe pkg PKGFILES=<folder with USRDIR>
ifeq ($(strip $(PSL1GHT)),)
$(error "set PSL1GHT")
endif
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
REPO := $(abspath $(ROOT)/..)
APP  ?= app

ifeq ($(APP),probe)
SRCS := $(REPO)/core/source/http.cpp $(REPO)/core/source/url.cpp $(ROOT)/source/probe.cpp $(REPO)/shared/ps3/rsxutil.cpp
else
$(error "APP must be probe")
endif
objname = $(subst /,__,$(patsubst $(REPO)/%.cpp,%.o,$(1)))
OFILES := $(foreach f,$(SRCS),$(call objname,$(f)))

# Before the rules, which read these.
APPID     := RMBR00001
CONTENTID := UP0001-$(APPID)_00-0000000000000000
TARGET    := RomMBridgeProbe
TITLE     := RomMBridge Probe
SFOXML    := $(ROOT)/sfo.xml
BUILDDIR  := $(CURDIR)
include $(PSL1GHT)/ppu_rules

# The SDK and copied code are system headers, so only our own code has to be free of warnings.
SYSTEM   := -isystem $(PORTLIBS)/include -isystem $(PSL1GHT)/ppu/include -isystem $(PSL1GHT)/ppu/include/simdmath \
            -isystem $(REPO)/shared/ps3 -isystem $(REPO)/shared/stb
WARNINGS := -Wall -Wextra -Werror
CXXFLAGS := -O2 -std=gnu++23 -mcpu=cell $(MACHDEP) -D_GLIBCXX11_USE_C99_STDIO -DRB_APP_ID=\"$(APPID)\" $(SYSTEM) \
            -I$(REPO)/core/include -ffile-prefix-map=$(REPO)/= -include $(REPO)/shared/ps3/compat.hpp
LDFLAGS  := $(MACHDEP) -Wl,--gc-sections -Wl,-Map,$(TARGET).map
# MBEDTLS: the folder with the optimized mbedTLS that ps3/build.sh makes. It must come first. The helper check doesn't link.
LIBPATHS := $(MBEDTLS:%=-L%) -L$(PORTLIBS)/lib $(LIBPSL1GHT_LIB)
LIBS     := -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -ljson-c -lz -lnetctl -lnet -lrsx -lgcm_sys -lio -lsysutil -lsysfs \
            -lsysmodule -lrt -llv2 -lm
LD       := $(CXX)

# What the menu helper will use. The console's menu process has no exceptions. Run by ps3/check-helper.sh.
HELPER := account batch check cue lease md5 places queue queue_file sha1 url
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
$(foreach f,$(SRCS),$(eval $(call cxx_rule,$(f))))
$(TARGET).elf: $(OFILES)
ifneq ($(filter pkg,$(MAKECMDGOALS)),)
ifeq ($(MBEDTLS),)
$(error set MBEDTLS, as ps3/build.sh does)
endif
endif
-include $(OFILES:.o=.d)
