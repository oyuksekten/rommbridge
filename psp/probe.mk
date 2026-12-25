# The PSP download test, with pspsdk's rules. Run by psp/build.sh inside sb-psp:2026.11, in a folder outside the repository.
REPO := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
NAME := $(shell sed -n 's/^inline constexpr char appName\[\] = "\(.*\)";$$/\1/p' $(REPO)/core/include/rb/name.hpp)
ifeq ($(strip $(NAME)),)
$(error "no appName in core/include/rb/name.hpp")
endif

TARGET := probe
OWN    := core/source/http.cpp core/source/url.cpp psp/source/probe.cpp psp/source/probe_cover.cpp psp/source/screen_psp.cpp
COPIED := $(addprefix shared/psp/source/,net.cpp net_plan.cpp dns.cpp dns_message.cpp clock.cpp entropy.cpp ark_stubs.S)
objname = $(subst /,__,$(basename $(1))).o
OBJS   := $(foreach f,$(OWN) $(COPIED),$(call objname,$(f)))

INCDIR   := $(REPO)/core/include $(REPO)/ps3/source $(REPO)/psp/source
CFLAGS   := -O2 -G0 -DRB_PSP -ffile-prefix-map=$(REPO)/= -DPSP_CLOCK_HOOKS -DPSP_ENTROPY_HOOKS -isystem $(REPO)/shared/psp/include -isystem $(REPO)/shared/stb
CXXFLAGS := -std=gnu++23
ASFLAGS  := $(CFLAGS)
LIBS     := -lcurl -ljson-c -lmbedtls -lmbedx509 -lmbedcrypto -lz -lstdc++ -lm -lpspnet_apctl -lpspnet -lpspwlan -lpsppower -lpspkubridge
# Name lookups go to shared/psp/source/dns.cpp, because the PSP's own can hang for good. socket: see psp/source/probe.cpp.
LDFLAGS  := -Wl,-Map=$(TARGET).map -Wl,--wrap=gethostbyname -Wl,--wrap=socket -Wl,--cref

BUILD_PRX       := 1
PSP_FW_VERSION  := 660
EXTRA_TARGETS   := EBOOT.PBP
PSP_EBOOT_TITLE := $(NAME) Probe
PSPSDK := $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak

define rule
$(call objname,$(1)): $(REPO)/$(1)
	$(if $(filter %.S,$(1)),$$(AS) $$(ASFLAGS),$$(CXX) $$(CXXFLAGS)) $(2) -c $$< -o $$@
endef
$(foreach f,$(OWN),$(eval $(call rule,$(f),-Wall -Wextra -Werror)))
$(foreach f,$(COPIED),$(eval $(call rule,$(f),-w)))
