# PanoBSD RV32 bsd.prog.mk

.if !defined(NOINCLUDE) && exists(${.CURDIR}/../Makefile.inc)
.include "${.CURDIR}/../Makefile.inc"
.endif

.SUFFIXES: .out .o .c .y .l .s .8 .7 .6 .5 .4 .3 .2 .1 .0

.8.0 .7.0 .6.0 .5.0 .4.0 .3.0 .2.0 .1.0:
	nroff -man ${.IMPSRC} > ${.TARGET} 2>/dev/null || cp ${.IMPSRC} ${.TARGET}

CFLAGS+=${COPTS}

BINGRP?=	bin
BINOWN?=	bin
BINMODE?=	555

LIBC?=		${SYSROOT}/usr/lib/libc.a
LIBARCHIVE?=	${SYSROOT}/usr/lib/libarchive.a
LIBCOMPAT?=	${SYSROOT}/usr/lib/libcompat.a
LIBCRYPTO?=	${SYSROOT}/usr/lib/libcrypto.a
LIBCURSES?=	${SYSROOT}/usr/lib/libcurses.a
LIBL?=		${SYSROOT}/usr/lib/libl.a
LIBKVM?=	${SYSROOT}/usr/lib/libkvm.a
LIBM?=		${SYSROOT}/usr/lib/libm.a
LIBMBEDTLS?=	${SYSROOT}/usr/lib/libmbedtls.a
LIBNCURSES?=	${SYSROOT}/usr/lib/libncurses.a
LIBOCURSES?=	${SYSROOT}/usr/lib/libocurses.a
LIBPANEL?=	${SYSROOT}/usr/lib/libpanel.a
LIBRESOLV?=	${SYSROOT}/usr/lib/libresolv.a
LIBSSL?=	${SYSROOT}/usr/lib/libssl.a
LIBTERM?=	${SYSROOT}/usr/lib/libtermcap.a
LIBTERMLIB?=	${SYSROOT}/usr/lib/libtermlib.a
LIBUTIL?=	${SYSROOT}/usr/lib/libutil.a
LIBZ?=		${SYSROOT}/usr/lib/libz.a

LDADD?=

.if defined(PROG)
.if defined(SRCS)

OBJS+=  ${SRCS:R:S/$/.o/g}

${PROG}: ${OBJS} ${LIBC} ${DPADD}
	${CC} ${LDFLAGS} -o ${.TARGET} ${OBJS} ${LDADD} -lmbedtls -lutil -lc -lgcc

.else

SRCS= ${PROG}.c

${PROG}: ${SRCS} ${LIBC} ${DPADD}
	${CC} ${CFLAGS} ${LDFLAGS} \
            -o ${.TARGET} ${.CURDIR}/${SRCS} ${LDADD} -lmbedtls -lutil -lc -lgcc

MKDEP=	-p

.endif

.if	!defined(MAN1) && !defined(MAN2) && !defined(MAN3) && \
	!defined(MAN4) && !defined(MAN5) && !defined(MAN6) && \
	!defined(MAN7) && !defined(MAN8) && !defined(NOMAN)
MAN1=	${PROG}.0
.endif
.endif

.if !defined(NOMAN)
MANALL=	${MAN1} ${MAN2} ${MAN3} ${MAN4} ${MAN5} ${MAN6} ${MAN7} ${MAN8}
.else
MANALL=
.endif
manpages: ${MANALL}

_PROGSUBDIR: .USE
.if defined(SUBDIR) && !empty(SUBDIR)
	@for entry in ${SUBDIR}; do \
		(echo "===> $$entry"; \
		if test -d ${.CURDIR}/$${entry}.${MACHINE}; then \
			cd ${.CURDIR}/$${entry}.${MACHINE} && ${MAKE} ${.TARGET:S/realinstall/install/:S/.depend/depend/}; \
		else \
			cd ${.CURDIR}/$${entry} && ${MAKE} ${.TARGET:S/realinstall/install/:S/.depend/depend/}; \
		fi); \
	done
.endif

.if !target(all)
.MAIN: all
all: ${PROG} ${MANALL} _PROGSUBDIR
.endif

.if !target(clean)
clean: _PROGSUBDIR
	rm -f a.out [Ee]rrs mklog ${PROG}.core ${PROG} ${OBJS} ${CLEANFILES}
.endif

.if !target(cleandir)
cleandir: _PROGSUBDIR
	rm -f a.out [Ee]rrs mklog ${PROG}.core ${PROG} ${OBJS} ${CLEANFILES}
	rm -f .depend ${MANALL}
.endif

.if !target(install)
.if !target(beforeinstall)
beforeinstall:
.endif
.if !target(afterinstall)
afterinstall:
.endif

realinstall: _PROGSUBDIR
.if defined(PROG)
	install -d ${DESTDIR}${BINDIR}
	@rm -f ${DESTDIR}${BINDIR}/${PROG}
	install -c -m 755 ${INSTALLFLAGS} ${PROG} ${DESTDIR}${BINDIR}/${PROG}
	${RVPREFIX}strip -s ${DESTDIR}${BINDIR}/${PROG} || true
	chmod ${BINMODE} ${DESTDIR}${BINDIR}/${PROG}
.endif
.if defined(LINKS) && !empty(LINKS)
	@set ${LINKS}; \
	while test $$# -ge 2; do \
		l=${DESTDIR}$$1; shift; \
		t=${DESTDIR}$$1; shift; \
		echo $$t -\> $$l; \
		rm -f $$t; \
		ln $$l $$t; \
	done; true
.endif

install: afterinstall maninstall
afterinstall: realinstall
realinstall: beforeinstall
.endif

.if !defined(NOMAN)
.include <bsd.man.mk>
.else
maninstall:
.endif
