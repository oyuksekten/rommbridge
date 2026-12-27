# RomMBridge for PSP, with pspsdk's rules. Run by psp/build.sh inside sb-psp:2026.11, in a folder outside the repository.
REPO := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
NAME := $(shell sed -n 's/^inline constexpr char appName\[\] = "\(.*\)";$$/\1/p' $(REPO)/core/include/rb/name.hpp)
ifeq ($(strip $(NAME)),)
$(error "no appName in core/include/rb/name.hpp")
endif

TARGET := rommbridge
OWN    := $(patsubst $(REPO)/%,%,$(sort $(wildcard $(REPO)/core/source/*.cpp))) \
          $(addprefix psp/source/,canvas.cpp choice.cpp disk_psp.cpp files_psp.cpp glyphs.cpp input.cpp layout.cpp log.cpp main.cpp net_psp.cpp \
            pictures.cpp pilot.cpp power.cpp screen_psp.cpp shell.cpp start_psp.cpp wifi.cpp window_psp.cpp) \
          shared/updates/feed.cpp
# shared/psp/source/net.cpp and net_plan.cpp are only for the download test: they take the whole network down to join again.
COPIED := $(addprefix shared/psp/source/,dns.cpp dns_message.cpp clock.cpp entropy.cpp) \
          shared/qrcodegen/qrcodegen.c shared/ui/sbui/nav.cpp shared/ui/ps/keyboard_text.cpp \
          shared/updates/monocypher/monocypher.c shared/updates/monocypher/monocypher-ed25519.c
objname = $(subst /,__,$(basename $(1))).o
OBJS   := $(foreach f,$(OWN) $(COPIED),$(call objname,$(f)))

# rb_updates.hpp, which psp/build.sh makes, is in the folder of the build.
INCDIR   := $(REPO)/core/include $(REPO)/psp/source $(CURDIR)
CFLAGS   := -O2 -G0 -DRB_PSP -ffile-prefix-map=$(REPO)/= -DPSP_CLOCK_HOOKS -DPSP_ENTROPY_HOOKS \
            $(addprefix -isystem $(REPO)/shared/,psp/include stb qrcodegen ui)
CXXFLAGS := -std=gnu++23
# The SDK's libraries of stubs come after everything that calls them, and each library has one source only: else psp-fixup-imports can't put
# its stubs together, and the PSP links them wrongly (tools/psp_imports.sh). psputility isn't here, because the C library calls it too and
# psp-gcc adds it after that.
LIBS     := -lcurl -ljson-c -lmbedtls -lmbedx509 -lmbedcrypto -lz -lstdc++ -lm -lpspgu -lpspge -lpspdmac -lpspdisplay -lpspctrl \
            -lpspnet_apctl -lpspnet_resolver -lpspnet -lpspwlan -lpspusb -lpsppower -lpspkubridge -lpspsystemctrl_user
# Name lookups go to shared/psp/source/dns.cpp, because the PSP's own can hang for good.
LDFLAGS  := -Wl,-Map=$(TARGET).map -Wl,--wrap=gethostbyname -Wl,--cref

BUILD_PRX       := 1
PSP_FW_VERSION  := 660
EXTRA_TARGETS   := EBOOT.PBP
PSP_EBOOT_TITLE := $(NAME)
PSP_EBOOT_ICON  := $(REPO)/psp/assets/ICON0.PNG
# The home menu's moving icon and background. They are kept as files (tools/psp_menu), so the build needs no ffmpeg.
PSP_EBOOT_ICON1 := $(REPO)/psp/assets/ICON1.PMF
PSP_EBOOT_PIC1  := $(REPO)/psp/assets/PIC1.PNG
PSPSDK := $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak

compiler_of = $(if $(filter %.c,$(1)),$$(CC) $$(CFLAGS),$$(CXX) $$(CXXFLAGS))
define rule
$(call objname,$(1)): $(REPO)/$(1)
	$(call compiler_of,$(1)) $(2) -c $$< -o $$@
endef
$(foreach f,$(OWN),$(eval $(call rule,$(f),-Wall -Wextra -Werror)))
$(foreach f,$(COPIED),$(eval $(call rule,$(f),-w)))
