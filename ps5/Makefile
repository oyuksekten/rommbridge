# The PS5's test helper and test app. Run by ps5/build.sh inside sb-ps5:0.50, in a folder outside the repository:
#   make -f <repo>/ps5/Makefile VERSION=<text> helper|test-app
REPO   := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
PREFIX := $(REPO)/ps5/prefix
CC     := $(PS5_PAYLOAD_SDK)/bin/prospero-clang
CXX    := $(PS5_PAYLOAD_SDK)/bin/prospero-clang++

LAUNCHER := $(addprefix ps5/launcher/,elfldr.c hbldr.c open_app.c proc_entry.c pt.c starter_mark.c whole_elf.c)
HELPER := ps5/helper/main.cpp ps5/helper/system_ps5.cpp ps5/helper/roots.S $(LAUNCHER) \
          $(addprefix core/source/,http.cpp sfo.cpp text.cpp url.cpp) \
          $(addprefix core/install/,hello_client.cpp hello_server.cpp helper_start.cpp package.cpp probe_log.cpp probe_steps.cpp starter_desk.cpp stream_server.cpp)
APP    := $(addprefix ps5/test-app/,first_steps.cpp fonts.S main.cpp starter_call.cpp) ps5/launcher/starter_mark.c core/install/hello_client.cpp \
          $(addprefix core/source/,http.cpp text.cpp url.cpp) $(addprefix shared/ui/ps/,bar_glyph.cpp gfx_sdl.cpp texture_pixels.cpp)
objects = $(patsubst %,%.o,$(1))
OBJECTS := $(sort $(call objects,$(HELPER) $(APP)))

# The SDK and copied code are system headers, so only our own code has to be free of warnings.
SYSTEM   := -isystem $(PREFIX)/include $(addprefix -isystem $(REPO)/shared/,ui stb)
WARNINGS := -Wall -Wextra -Werror
FLAGS    := -O2 -D_BSD_SOURCE -I$(REPO)/core/include $(SYSTEM) -ffile-prefix-map=$(REPO)/=

NET := -lcurl -lmbedtls -lmbedx509 -lmbedcrypto
helper: helper.elf
test-app: test-app.elf
# waitpid gets a deadline: see launcher/hbldr.c.
helper.elf: $(call objects,$(HELPER)) helper-crt1.o
	$(CXX) -nostartfiles -Wno-unused-command-line-argument -o $@ $^ -L$(PREFIX)/lib -Wl,--wrap=waitpid -Wl,-Map=helper.map \
	    $(NET) -ljson-c -lSceUserService -lSceSystemService -lSceNet -lkernel_sys -lpthread
# The SDK's start code with its table of processes visible, for launcher/proc_entry.c. Its size is that of rb_proc_entry[100].
helper-crt1.o: $(PS5_PAYLOAD_SDK)/target/lib/crt1.o
	$(PS5_PAYLOAD_SDK)/bin/prospero-nm -S $< | grep -q ' 0000000000000640 b proc_cache$$'
	$(PS5_PAYLOAD_SDK)/bin/prospero-objcopy --globalize-symbol=proc_cache $< $@
# pthread_setspecific: see test-app/starter_call.hpp.
test-app.elf: $(call objects,$(APP))
	$(CXX) -o $@ $^ -L$(PREFIX)/lib -Wl,--wrap=pthread_setspecific -Wl,-Map=test-app.map -lSDL2 $(NET) -lSceVideoOut -lScePad -lSceUserService -lSceSystemService \
	    -lSceAudioOut -lSceImeDialog -lSceKeyboard -lSceSysmodule -lSceNet -lkernel_sys -lpthread

# Copied and unchanged, or hardly.
shared/%: WARNINGS := -w
ps5/launcher/elfldr.c.o ps5/launcher/pt.c.o: WARNINGS := -Wall -Werror
ps5/launcher/hbldr.c.o ps5/launcher/proc_entry.c.o ps5/launcher/starter_mark.c.o ps5/launcher/whole_elf.c.o: WARNINGS := -Wall -Werror
ps5/helper/main.cpp.o: FLAGS += -DRB_VERSION=\"$(VERSION)\"
$(filter %.cpp.o,$(OBJECTS)): %.cpp.o: $(REPO)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++23 $(FLAGS) $(WARNINGS) -c -o $@ $<
$(filter %.c.o,$(OBJECTS)): %.c.o: $(REPO)/%.c
	@mkdir -p $(dir $@)
	$(CC) -std=gnu11 $(FLAGS) $(WARNINGS) -c -o $@ $<
$(filter %.S.o,$(OBJECTS)): %.S.o: $(REPO)/%.S
	@mkdir -p $(dir $@)
	$(CC) -I$(REPO) -c -o $@ $<
.PHONY: helper test-app
