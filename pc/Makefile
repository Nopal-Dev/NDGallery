# PC test build (run from the project root: make -f pc/Makefile)
CC      := gcc
CFLAGS  := -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-unused-result -Wno-format-truncation -DNXGALLERY_PC -Isource
SRC     := source/app.c source/gfx.c source/settings.c source/server.c source/qrcodegen.c source/player.c source/updater.c \
           pc/platform_pc.c pc/main_pc.c
LIBS    := -lavformat -lavcodec -lswscale -lswresample -lavutil -lmbedtls -lmbedx509 -lmbedcrypto -lm -lpthread

pc/nxgallery_pc: $(SRC) source/*.h
	$(CC) $(CFLAGS) -o $@ $(SRC) $(LIBS)

clean:
	rm -f pc/nxgallery_pc
