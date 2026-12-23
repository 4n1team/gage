# N-Gage - launcher/runner of the N-Gage compatibility layer (Nokia 808 PureView). Built like the GOS apps.
TEMPLATE = app
TARGET = NGage
QT += core gui opengl
CONFIG += release
CONFIG -= debug
HEADERS += gage_ver.h ngimport.h nghost.h ng.h ng_host.h ng_font.h ngkeys.h nggames.h ngpad.h
SOURCES += main.cpp ngimport.c nghost.cpp ng_core.c ng_euser.c ng_fs.c ng_fw.c ng_gfx.c ng_math.c ng_zlib.c ng_ws.c
isEmpty(GOS_CAPS): GOS_CAPS = LocalServices ReadUserData WriteUserData UserEnvironment
symbian {
    QMAKE_LINK = /toolchain/bin/symbian-gcce-link
    TARGET.UID3 = 0xE0A11841
    TARGET.CAPABILITY = $$GOS_CAPS
    TARGET.EPOCSTACKSIZE = 0x30000
    TARGET.EPOCHEAPSIZE = 0x100000 0x4000000
    DEPLOYMENT.display_name = GΔGE
    QMAKE_CFLAGS += -march=armv6 -marm -O2 -fno-strict-aliasing -fno-builtin
    QMAKE_CXXFLAGS += -fpermissive -march=armv6 -O2
    QMAKE_ELF2E32_FLAGS -= --compressionmethod bytepair
    QMAKE_ELF2E32_FLAGS += --compressionmethod inflate
    LIBS += -llibz -leuser -lefsrv -lcone -leikcore -lavkon -lws32 -lmediaclientaudiostream -lhal -lsensrvclient -lsensrvutil -lhwrmvibraclient -ltouchfeedback -lcentralrepository -lremconcoreapi{000a0000} -lremconinterfacebase{000a0000}
    ASM_SOURCES = ng_asm.S
    asm.input = ASM_SOURCES
    asm.output = ${QMAKE_FILE_BASE}_asm.o
    asm.commands = arm-none-symbianelf-gcc -c -x assembler-with-cpp -march=armv6 -mthumb-interwork -msoft-float ${QMAKE_FILE_IN} -o ${QMAKE_FILE_OUT}
    asm.variable_out = OBJECTS
    QMAKE_EXTRA_COMPILERS += asm
}
