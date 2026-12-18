# PanoBSD RV32 sys.mk (derived from 4.4BSD sys.mk 8.2)

unix		?= We run UNIX.
MACHINE_ARCH	=  riscv32
MACHINE		=  riscv
NOPROFILE	=  True

.SUFFIXES: .out .a .ln .o .c .F .f .e .r .y .l .s .cl .p .h

.LIBS:		.a

BSDSRC		?= /home/grizzly/panologic/panobsd
SYSROOT		?= ${BSDSRC}/build/sysroot
DESTDIR		?= ${SYSROOT}
RVPREFIX	?= riscv64-unknown-elf-

RV_ARCH_FLAGS	= -march=rv32imac_zba_zbb_zbs_zicsr_zifencei -mabi=ilp32

AR		?= ${RVPREFIX}ar
ARFLAGS		?= rcs
RANLIB		?= ${RVPREFIX}ranlib

AS		?= ${RVPREFIX}as ${RV_ARCH_FLAGS}
AFLAGS		?=

CC		?= ${RVPREFIX}gcc ${RV_ARCH_FLAGS}
USRINCLUDE	?= -I${SYSROOT}/usr/include -I${BSDSRC}/lib/libc/riscv
CFLAGS		?= -Os -fno-builtin -fno-pic -fno-stack-protector -fcommon \
		   -std=gnu89 -nostdinc ${USRINCLUDE} \
		   -D__BSD_VISIBLE=1 -DNO_YP -DNLS=0 \
		   -Wno-implicit-int -Wno-implicit-function-declaration \
		   -Wno-return-type -Wno-pointer-sign -Wno-format -Wno-unused \
		   -Wno-char-subscripts -Wno-parentheses

CPP		?= ${RVPREFIX}gcc ${RV_ARCH_FLAGS} -E

LEX		?= flex
LFLAGS		?=

LD		?= ${RVPREFIX}ld
LDFLAGS		?= -nostdlib -static \
		   -Wl,-z,max-page-size=4096,-z,common-page-size=4096 \
		   -Wl,--gc-sections \
		   -L${SYSROOT}/usr/lib \
		   -T ${BSDSRC}/lib/csu/riscv/elf32-riscv.ld \
		   ${SYSROOT}/usr/lib/crt0.o

SHELL		?= sh

YACC		?= byacc
YFLAGS		?= -d

.c:
	${CC} ${CFLAGS} ${LDFLAGS} ${.IMPSRC} -o ${.TARGET} -lc -lgcc

.c.o:
	${CC} ${CFLAGS} -c ${.IMPSRC} -o ${.TARGET}

.s.o:
	${AS} ${AFLAGS} -o ${.TARGET} ${.IMPSRC}

.y.o:
	${YACC} ${YFLAGS} ${.IMPSRC}
	${CC} ${CFLAGS} -c y.tab.c -o ${.TARGET}
	rm -f y.tab.c

.l.o:
	${LEX} ${LFLAGS} ${.IMPSRC}
	${CC} ${CFLAGS} -c lex.yy.c -o ${.TARGET}
	rm -f lex.yy.c

.y.c:
	${YACC} ${YFLAGS} ${.IMPSRC}
	mv y.tab.c ${.TARGET}

.l.c:
	${LEX} ${LFLAGS} ${.IMPSRC}
	mv lex.yy.c ${.TARGET}
