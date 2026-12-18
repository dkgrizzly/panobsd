# PanoBSD RV32 bsd.port.mk

.include <bsd.prog.mk>

OS!=		uname -s

FAKEDIR=	${.CURDIR}/work
PREFIX=		/usr/local
SBININSTALL?=	No
.if ${SBININSTALL} == "Yes"
BINDIR=		${PREFIX}/sbin
.else
BINDIR=		${PREFIX}/bin
.endif
LOCALBASE=	${PREFIX}
MANDIR=		${PREFIX}/man/man
PKGNAME=	${PORT}-${V}
PORTSDIR?=	${.CURDIR}/../..
PKGDIR?=	${PORTSDIR}/packages
ARCH?=		riscv32

# Always prefer ncurses <curses.h> for ports and link against RV32 sysroot libs even when DESTDIR=${FAKEDIR}
CFLAGS:=	-I${SYSROOT}/usr/include/ncurses ${CFLAGS}
LDFLAGS+=	-L${SYSROOT}/usr/lib

build: all

fake: build
	rm -rf ${FAKEDIR}
	mkdir -p ${FAKEDIR}/usr
.if defined(PROG)
	DESTDIR=${FAKEDIR} ${MAKE} install
.else
	DESTDIR=${FAKEDIR} ${MAKE} do-install
.endif

CONTROLFILES=control
.if exists(${.CURDIR}/conffiles)
CONTROLFILES+=conffiles
.endif
.if exists(${.CURDIR}/preinst)
CONTROLFILES+=preinst
.endif
.if exists(${.CURDIR}/postinst)
CONTROLFILES+=postinst
.endif
.if exists(${.CURDIR}/prerm)
CONTROLFILES+=prerm
.endif
.if exists(${.CURDIR}/postrm)
CONTROLFILES+=postrm
.endif

package: fake
	@echo -n "Creating ${PKGNAME}_${ARCH} package... "
	@mkdir -p ${FAKEDIR}/_ctrl ${PKGDIR}
	@cp ${CONTROLFILES} ${FAKEDIR}/_ctrl/
	@if [ ! -f ${FAKEDIR}/_ctrl/control ]; then \
		echo "Package: ${PORT}" > ${FAKEDIR}/_ctrl/control; \
		echo "Version: ${V}" >> ${FAKEDIR}/_ctrl/control; \
		echo "Description: ${PORT}" >> ${FAKEDIR}/_ctrl/control; \
		echo "Architecture: ${ARCH}" >> ${FAKEDIR}/_ctrl/control; \
		echo "Installed-Size: 0" >> ${FAKEDIR}/_ctrl/control; \
	fi
	@sz=`du -sb ${FAKEDIR}/usr 2>/dev/null | cut -f1`; \
	[ -n "$$sz" ] || sz=0; \
	sed -i "/^Architecture:/s/:.*/: ${ARCH}/" ${FAKEDIR}/_ctrl/control; \
	sed -i "/^Installed-Size:/s/:.*/: $$sz/" ${FAKEDIR}/_ctrl/control
	@(cd ${FAKEDIR} && tar --owner=0 --group=0 -cz -f data.tar.gz usr/)
	@(cd ${FAKEDIR}/_ctrl && tar --owner=0 --group=0 -cz -f ${FAKEDIR}/control.tar.gz .)
	@echo 2.0 > ${FAKEDIR}/debian-binary
	@(cd ${FAKEDIR} && /usr/bin/ar rcs ${PKGNAME}_${ARCH}.ar debian-binary control.tar.gz data.tar.gz >/dev/null 2>&1)
	@mv ${FAKEDIR}/${PKGNAME}_${ARCH}.ar ${PKGDIR}/${PKGNAME}_${ARCH}.ar
	@echo "done!"

clean-work: cleandir
	rm -rf ${FAKEDIR}

clean-package:
	rm -f ${PKGDIR}/${PKGNAME}_${ARCH}.ar

clean-all: clean-work clean-package
