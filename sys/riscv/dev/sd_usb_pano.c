/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 */

#include "sd.h"
#if NSD > 0

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/buf.h>
#include <sys/conf.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/fcntl.h>
#include <sys/disklabel.h>
#include <sys/dkstat.h>
#include <sys/malloc.h>
#include <sys/proc.h>
#include <sys/errno.h>
#include <sys/syslog.h>

#include <ufs/ufs/dinode.h>
#include <ufs/ffs/fs.h>

#include <machine/machConst.h>
#include <machine/usb_ulpi.h>
#include <machine/sdio.h>

#define sdunit(dev)     ((minor(dev) >> 3) & 7)
#define sdpart(dev)     (minor(dev) & 7)
#define RAWPART         0
#define NPARTITIONS     4
#define SECTSIZE        512u
#define MBR_MAGIC0      0x55u
#define MBR_MAGIC1      0xAAu

struct sd_softc {
	struct diskpart       part[NPARTITIONS + 1];
	int                   attached;
	int                   ready;
	int                   is_mock;
	int                   open;
	int                   dkindex;
	u_int                 copenpart;
	u_int                 bopenpart;
	u_int                 openpart;
	u_int32_t             total_sectors;
	u_int32_t             block_size;
	u_int32_t             tag;
	u_int8_t              dt_in;
	u_int8_t              dt_out;
	struct ulpi_msc_info  msc;
	u_int8_t             *mock_buf;
	u_int32_t             mock_bytes;
	char                  vendor[9];
	char                  product[17];
};

static struct sd_softc sddrives[NSD];
static u_int8_t __attribute__((aligned(4))) sd_sec_buf[1536];

extern int dkn;
extern int physio __P((void (*)(struct buf *), struct buf *, dev_t,
    int, u_int (*)(struct buf *), struct uio *));
extern u_int minphys __P((struct buf *));

static void
sd_delay_us(u_int32_t us)
{
	u_int32_t t0 = PANO_TIME_US_LO;
	while ((u_int32_t)(PANO_TIME_US_LO - t0) < us)
		;
}

static void
wr32le(u_int8_t *p, u_int32_t v)
{
	p[0] = (u_int8_t)(v & 0xFFu);
	p[1] = (u_int8_t)((v >> 8) & 0xFFu);
	p[2] = (u_int8_t)((v >> 16) & 0xFFu);
	p[3] = (u_int8_t)(v >> 24);
}

static u_int32_t
rd32le(const u_int8_t *p)
{
	return (u_int32_t)p[0] | ((u_int32_t)p[1] << 8) |
	       ((u_int32_t)p[2] << 16) | ((u_int32_t)p[3] << 24);
}

static u_int32_t
rd32be(const u_int8_t *p)
{
	return ((u_int32_t)p[0] << 24) | ((u_int32_t)p[1] << 16) |
	       ((u_int32_t)p[2] << 8)  | (u_int32_t)p[3];
}

static void
sd_trim_ascii(char *s, int n)
{
	int i;
	s[n] = '\0';
	for (i = n - 1; i >= 0; i--) {
		if (s[i] == ' ' || s[i] == '\0')
			s[i] = '\0';
		else
			break;
	}
}

/*
 * In-kernel SCSI Bulk-Only Transport responder used only when mock disk
 * mode is explicitly attached on sd1 for Verilator and host self-tests.
 */
static int
sd_mock_bbb(struct sd_softc *sc, const u_int8_t cbw[31],
    void *data, u_int32_t data_len, u_int8_t csw[13])
{
	u_int8_t op = cbw[15];
	u_int32_t tag = rd32le(cbw + 4);
	u_int32_t nsec = sc->mock_bytes / SECTSIZE;
	u_int8_t status = 0;

	if (rd32le(cbw + 0) != 0x43425355u || !sc->mock_buf || nsec == 0u)
		return -1;

	switch (op) {
	case 0x00u: /* TEST UNIT READY */
		break;
	case 0x03u: /* REQUEST SENSE */
		if (data && data_len >= 18u) {
			bzero(data, 18u);
			((u_int8_t *)data)[0] = 0x70u;
		}
		break;
	case 0x12u: /* INQUIRY */
		if (data && data_len >= 36u) {
			u_int8_t *inq = (u_int8_t *)data;
			bzero(inq, 36u);
			inq[0] = 0x00u;
			inq[1] = 0x80u;
			inq[2] = 0x04u;
			inq[3] = 0x02u;
			inq[4] = 31u;
			bcopy("PanoBSD ", inq + 8, 8);
			bcopy("Mock USB Disk   ", inq + 16, 16);
		}
		break;
	case 0x25u: /* READ CAPACITY(10) */
		if (data && data_len >= 8u) {
			u_int8_t *cap = (u_int8_t *)data;
			u_int32_t last_lba = nsec - 1u;
			cap[0] = (u_int8_t)(last_lba >> 24);
			cap[1] = (u_int8_t)(last_lba >> 16);
			cap[2] = (u_int8_t)(last_lba >> 8);
			cap[3] = (u_int8_t)(last_lba & 0xFFu);
			cap[4] = 0u;
			cap[5] = 0u;
			cap[6] = (u_int8_t)(SECTSIZE >> 8);
			cap[7] = (u_int8_t)(SECTSIZE & 0xFFu);
		}
		break;
	case 0x28u: /* READ(10) */
	case 0x2Au: { /* WRITE(10) */
		u_int32_t lba = rd32be(cbw + 17);
		u_int32_t cnt = ((u_int32_t)cbw[22] << 8) | cbw[23];
		u_int32_t bytes = cnt * SECTSIZE;
		if (lba >= nsec || cnt > nsec - lba || bytes > data_len) {
			status = 1u;
			break;
		}
		if (op == 0x28u)
			bcopy(sc->mock_buf + (lba * SECTSIZE), data, bytes);
		else
			bcopy(data, sc->mock_buf + (lba * SECTSIZE), bytes);
		break;
	}
	default:
		status = 1u;
		break;
	}

	bzero(csw, 13u);
	wr32le(csw + 0, 0x53425355u); /* "USBS" */
	wr32le(csw + 4, tag);
	csw[12] = status;
	return 0;
}

static void
sd_clear_halt(int unit, u_int8_t ep, u_int8_t *dt)
{
	(void)ulpi_msc_ctrl_xfer(unit, 0x02u, 0x01u, 0x0000u, ep, NULL, 0u);
	*dt = 0u;
}

static void
sd_bot_reset_recovery(int unit, struct sd_softc *sc)
{
	(void)ulpi_msc_ctrl_xfer(unit, 0x21u, 0xFFu, 0x0000u, sc->msc.iface, NULL, 0u);
	sd_delay_us(100000u);
	sd_clear_halt(unit, sc->msc.ep_in, &sc->dt_in);
	sd_clear_halt(unit, sc->msc.ep_out, &sc->dt_out);
}

static int
sd_bot_scsi_cmd(int unit, struct sd_softc *sc, const u_int8_t *cdb,
    u_int8_t cdb_len, void *data, u_int32_t data_len, int dir_in)
{
	u_int8_t cbw[31], csw[13];
	u_int8_t i;
	int rc;

	bzero(cbw, sizeof(cbw));
	wr32le(cbw + 0, 0x43425355u); /* "USBC" */
	wr32le(cbw + 4, ++sc->tag);
	wr32le(cbw + 8, data_len);
	cbw[12] = dir_in ? 0x80u : 0x00u;
	cbw[13] = 0u;
	cbw[14] = cdb_len;
	for (i = 0; i < cdb_len && i < 16u; i++)
		cbw[15u + i] = cdb[i];

	if (sc->is_mock) {
		bzero(csw, sizeof(csw));
		if (sd_mock_bbb(sc, cbw, data, data_len, csw) < 0)
			return -1;
		if (rd32le(csw + 0) != 0x53425355u ||
		    rd32le(csw + 4) != sc->tag || csw[12] != 0u)
			return -1;
		return 0;
	}

	rc = ulpi_msc_bulk_xfer(unit, sc->msc.ep_out, 0, sc->msc.mps_out,
	    &sc->dt_out, cbw, 31u);
	if (rc < 0) {
		sd_bot_reset_recovery(unit, sc);
		return -1;
	}

	if (data_len > 0u) {
		u_int8_t ep = dir_in ? sc->msc.ep_in : sc->msc.ep_out;
		u_int16_t mps = dir_in ? sc->msc.mps_in : sc->msc.mps_out;
		u_int8_t *dt = dir_in ? &sc->dt_in : &sc->dt_out;

		rc = ulpi_msc_bulk_xfer(unit, ep, dir_in, mps, dt, data, data_len);
		if (rc == -2) {
			sd_clear_halt(unit, ep, dt);
		} else if (rc < 0 || (!dir_in && rc < (int)data_len)) {
			sd_bot_reset_recovery(unit, sc);
			return -1;
		}
	}

	bzero(csw, sizeof(csw));
	rc = ulpi_msc_bulk_xfer(unit, sc->msc.ep_in, 1, sc->msc.mps_in,
	    &sc->dt_in, csw, 13u);
	if (rc == -2) {
		sd_clear_halt(unit, sc->msc.ep_in, &sc->dt_in);
		rc = ulpi_msc_bulk_xfer(unit, sc->msc.ep_in, 1, sc->msc.mps_in,
		    &sc->dt_in, csw, 13u);
	}
	if (rc < 13 || rd32le(csw + 0) != 0x53425355u ||
	    rd32le(csw + 4) != sc->tag || csw[12] == 2u) {
		sd_bot_reset_recovery(unit, sc);
		return -1;
	}
	if (csw[12] != 0u)
		return -(100 + (int)csw[12]);
	return 0;
}

static int
sd_rw_sectors(int unit, u_int32_t lba, u_int32_t count, void *buf, int dir_in)
{
	struct sd_softc *sc = &sddrives[unit];
	u_int8_t *ptr = (u_int8_t *)buf;
	u_int32_t rem = count;
	u_int32_t cur = lba;
	u_int8_t opcode = dir_in ? 0x28u : 0x2Au;

	if (!sc->ready)
		return -1;

	while (rem > 0u) {
		u_int32_t chunk = (rem > 8u) ? 8u : rem;
		u_int8_t cdb[10];
		int attempt, rc = -1;

		cdb[0] = opcode;
		cdb[1] = 0u;
		cdb[2] = (u_int8_t)(cur >> 24);
		cdb[3] = (u_int8_t)(cur >> 16);
		cdb[4] = (u_int8_t)(cur >> 8);
		cdb[5] = (u_int8_t)(cur & 0xFFu);
		cdb[6] = 0u;
		cdb[7] = (u_int8_t)(chunk >> 8);
		cdb[8] = (u_int8_t)(chunk & 0xFFu);
		cdb[9] = 0u;

		for (attempt = 0; attempt < 4; attempt++) {
			rc = sd_bot_scsi_cmd(unit, sc, cdb, 10u, ptr,
			    chunk * SECTSIZE, dir_in);
			if (rc == 0)
				break;
			if (rc <= -100) {
				u_int8_t sense[18];
				u_int8_t cdb_rs[6] = { 0x03u, 0u, 0u, 0u, 18u, 0u };
				(void)sd_bot_scsi_cmd(unit, sc, cdb_rs, 6u, sense, 18u, 1);
			}
			if (!sc->is_mock)
				sd_delay_us(50000u);
		}
		if (rc < 0) {
			printf("sd%d: %s lba=%u cnt=%u failed (rc=%d)\n",
			    unit, dir_in ? "read" : "write", cur, chunk, rc);
			return -1;
		}
		cur += chunk;
		ptr += chunk * SECTSIZE;
		rem -= chunk;
	}
	return 0;
}

static void
sd_read_label(int unit, struct sd_softc *sc)
{
	int i, found_mbr = 0;

	bzero(&sc->part[1], sizeof(sc->part[0]) * NPARTITIONS);
	sc->part[RAWPART].dp_type = PTYPE_UNUSED;
	sc->part[RAWPART].dp_offset = 0u;
	sc->part[RAWPART].dp_size = sc->total_sectors;

	if (sd_rw_sectors(unit, 0u, 1u, sd_sec_buf, 1) != 0) {
		printf("sd%d: failed to read sector 0\n", unit);
		return;
	}

	if (sd_sec_buf[510] == MBR_MAGIC0 && sd_sec_buf[511] == MBR_MAGIC1) {
		for (i = 0; i < NPARTITIONS; i++) {
			const u_int8_t *e = sd_sec_buf + 446 + (i * 16);
			u_int8_t ptype = e[4];
			u_int32_t start = rd32le(e + 8);
			u_int32_t size = rd32le(e + 12);

			if (ptype != 0u && size > 0u && start < sc->total_sectors) {
				if (start + size > sc->total_sectors)
					size = sc->total_sectors - start;
				sc->part[1 + i].dp_status = e[0];
				sc->part[1 + i].dp_type   = ptype;
				sc->part[1 + i].dp_offset = start;
				sc->part[1 + i].dp_size   = size;
				found_mbr = 1;
				printf("sd%d%c: type 0x%02x start %u size %u kbytes\n",
				    unit, 'a' + i, ptype, start, size / 2u);
			}
		}
	}

	if (!found_mbr && sc->total_sectors > 19u) {
		if (sd_rw_sectors(unit, 16u, 3u, sd_sec_buf, 1) == 0) {
			struct fs *fs = (struct fs *)sd_sec_buf;
			if (fs->fs_magic == FS_MAGIC) {
				sc->part[1].dp_status = DP_ACTIVE;
				sc->part[1].dp_type   = PTYPE_BSDFFS;
				sc->part[1].dp_offset = 0u;
				sc->part[1].dp_size   = sc->total_sectors;
				printf("sd%da: raw FFS size %u kbytes\n",
				    unit, sc->total_sectors / 2u);
			}
		}
	}
}

static int
sd_probe_unit(int unit)
{
	struct sd_softc *sc = &sddrives[unit];
	u_int8_t inq[36], cap[8], sense[18];
	u_int8_t cdb_inq[6] = { 0x12u, 0u, 0u, 0u, 36u, 0u };
	u_int8_t cdb_tur[6] = { 0x00u, 0u, 0u, 0u, 0u, 0u };
	u_int8_t cdb_rs[6]  = { 0x03u, 0u, 0u, 0u, 18u, 0u };
	u_int8_t cdb_cap[10] = { 0x25u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u };
	int retry, inq_rc = -1, cap_rc = -1;

	for (retry = 0; retry < 5; retry++) {
		bzero(inq, sizeof(inq));
		inq_rc = sd_bot_scsi_cmd(unit, sc, cdb_inq, 6u, inq, 36u, 1);
		if (inq_rc == 0)
			break;
		(void)sd_bot_scsi_cmd(unit, sc, cdb_rs, 6u, sense, 18u, 1);
		if (!sc->is_mock)
			sd_delay_us(20000u);
	}
	if (inq_rc < 0)
		return -1;
	bcopy(inq + 8, sc->vendor, 8);
	sd_trim_ascii(sc->vendor, 8);
	bcopy(inq + 16, sc->product, 16);
	sd_trim_ascii(sc->product, 16);

	for (retry = 0; retry < 10; retry++) {
		if (sd_bot_scsi_cmd(unit, sc, cdb_tur, 6u, NULL, 0u, 0) == 0)
			break;
		(void)sd_bot_scsi_cmd(unit, sc, cdb_rs, 6u, sense, 18u, 1);
		if (!sc->is_mock)
			sd_delay_us(20000u);
	}

	bzero(cap, sizeof(cap));
	for (retry = 0; retry < 5; retry++) {
		cap_rc = sd_bot_scsi_cmd(unit, sc, cdb_cap, 10u, cap, 8u, 1);
		if (cap_rc == 0)
			break;
		(void)sd_bot_scsi_cmd(unit, sc, cdb_rs, 6u, sense, 18u, 1);
		if (!sc->is_mock)
			sd_delay_us(20000u);
	}
	if (cap_rc < 0)
		return -1;

	sc->total_sectors = rd32be(cap + 0) + 1u;
	sc->block_size    = rd32be(cap + 4);
	if (sc->block_size != SECTSIZE || sc->total_sectors == 0u)
		return -1;

	sc->ready = 1;
	sc->attached = 1;
	printf("sd%d: %s %s (%u kbytes, %u sectors)\n",
	    unit, sc->vendor, sc->product,
	    sc->total_sectors / 2u, sc->total_sectors);
	sd_read_label(unit, sc);
	return 0;
}

static int
sd_attach_unit(int unit)
{
	struct sd_softc *sc;
	struct ulpi_msc_info info;
	int dk, opens;

	if (unit < 0 || unit >= NSD)
		return -1;
	if (ulpi_msc_get_info(unit, &info) != 0)
		return -1;

	sc = &sddrives[unit];
	dk = sc->dkindex;
	opens = sc->open;
	bzero(sc, sizeof(*sc));
	sc->dkindex = dk;
	sc->open = opens;
	sc->msc = info;
	sc->is_mock = 0;

	if (sd_probe_unit(unit) != 0) {
		bzero(sc, sizeof(*sc));
		sc->dkindex = -1;
		sc->open = opens;
		return -1;
	}
	if (sc->dkindex < 0 && dkn < DK_NDRIVE) {
		sc->dkindex = dkn++;
		dk_ndrive = dkn;
	}
	return 0;
}

void
sd_pano_attach(int unused)
{
	int unit;

	(void)unused;
	bzero(sddrives, sizeof(sddrives));
	for (unit = 0; unit < NSD; unit++) {
		sddrives[unit].dkindex = -1;
		(void)sd_attach_unit(unit);
	}
}

int
sd_unit_present(int unit)
{
	if (unit < 0 || unit >= NSD)
		return 0;
	return sddrives[unit].ready;
}

int
sd_wait_unit(int unit, int max_ms)
{
	int waited = 0;

	if (unit != 0 || sddrives[0].ready)
		return sd_unit_present(unit);

	while (waited < max_ms) {
		(void)ulpi_msc_rescan();
		(void)sd_attach_unit(0);
		if (sddrives[0].ready)
			return 1;
		sd_delay_us(200000u);
		waited += 200;
	}
	return sd_unit_present(unit);
}

int
sd_find_swap_part(int unit)
{
	int i;

	if (unit < 0 || unit >= NSD || !sddrives[unit].ready)
		return 0;
	for (i = 1; i <= NPARTITIONS; i++) {
		if (sddrives[unit].part[i].dp_type == PTYPE_SWAP &&
		    sddrives[unit].part[i].dp_size > 0u)
			return i;
	}
	return 0;
}

int
sdopen(dev_t dev, int flags, int mode, struct proc *p)
{
	int unit = sdunit(dev);
	int part = sdpart(dev);
	struct sd_softc *sc;
	u_int mask, i;

	(void)flags;
	(void)p;
	if (unit >= NSD || part > NPARTITIONS)
		return ENXIO;
	sc = &sddrives[unit];

	if (unit == 0 && !sc->ready && !sc->is_mock) {
		(void)ulpi_msc_rescan();
		(void)sd_attach_unit(0);
	}

	if (!sc->ready) {
		if (unit == 1 && part == RAWPART) {
			sc->open++;
			return 0;
		}
		return ENXIO;
	}
	if (part != RAWPART && sc->part[part].dp_size == 0u)
		return ENXIO;

	sc->open++;
	mask = 1u << part;
	if (part != RAWPART && !(sc->openpart & mask)) {
		u_int32_t start = sc->part[part].dp_offset;
		u_int32_t end = start + sc->part[part].dp_size;

		for (i = 1u; i <= NPARTITIONS; i++) {
			struct diskpart *pp = &sc->part[i];
			if ((int)i == part || pp->dp_size == 0u)
				continue;
			if (pp->dp_offset + pp->dp_size <= start ||
			    pp->dp_offset >= end)
				continue;
			if (sc->openpart & (1u << i))
				log(LOG_WARNING,
				    "sd%d%c: overlaps open partition (sd%d%c)\n",
				    unit, part + 'a' - 1, unit, (int)i + 'a' - 1);
		}
	}

	sc->openpart |= mask;
	if (mode == S_IFCHR)
		sc->copenpart |= mask;
	else if (mode == S_IFBLK)
		sc->bopenpart |= mask;
	return 0;
}

int
sdclose(dev_t dev, int flags, int mode, struct proc *p)
{
	int unit = sdunit(dev);
	int part = sdpart(dev);
	struct sd_softc *sc;

	(void)flags;
	(void)mode;
	(void)p;
	if (unit >= NSD || part > NPARTITIONS)
		return ENXIO;
	sc = &sddrives[unit];
	if (sc->open > 0)
		sc->open--;
	return 0;
}

void
sdstrategy(struct buf *bp)
{
	int unit = sdunit(bp->b_dev);
	int part = sdpart(bp->b_dev);
	struct sd_softc *sc;
	struct diskpart *pp;
	u_int32_t maxsz, sz, offset;
	int s, rc;

	if (unit >= NSD || part > NPARTITIONS || bp->b_blkno < 0) {
		bp->b_error = EINVAL;
		goto bad;
	}
	sc = &sddrives[unit];
	if (!sc->ready) {
		bp->b_error = ENXIO;
		goto bad;
	}

	pp = &sc->part[part];
	maxsz = pp->dp_size;
	sz = (u_int32_t)((bp->b_bcount + DEV_BSIZE - 1) >> DEV_BSHIFT);
	offset = (u_int32_t)bp->b_blkno + pp->dp_offset;

	if ((u_int32_t)bp->b_blkno >= maxsz) {
		if ((u_int32_t)bp->b_blkno == maxsz) {
			bp->b_resid = bp->b_bcount;
			biodone(bp);
			return;
		}
		bp->b_error = EINVAL;
		goto bad;
	}
	if ((u_int32_t)bp->b_blkno + sz > maxsz) {
		sz = maxsz - (u_int32_t)bp->b_blkno;
		bp->b_bcount = (long)(sz << DEV_BSHIFT);
	}
	if (sz == 0u) {
		bp->b_resid = bp->b_bcount;
		biodone(bp);
		return;
	}

	if (sc->dkindex >= 0) {
		dk_busy |= 1 << sc->dkindex;
		dk_xfer[sc->dkindex]++;
		dk_wds[sc->dkindex] += bp->b_bcount >> 6;
	}

	s = splbio();
	rc = sd_rw_sectors(unit, offset, sz, bp->b_un.b_addr,
	    (bp->b_flags & B_READ) ? 1 : 0);
	splx(s);

	if (sc->dkindex >= 0)
		dk_busy &= ~(1 << sc->dkindex);

	if (rc != 0) {
		bp->b_error = EIO;
		goto bad;
	}
	bp->b_resid = 0;
	biodone(bp);
	return;

bad:
	bp->b_flags |= B_ERROR;
	biodone(bp);
}

int
sdsize(dev_t dev)
{
	int unit = sdunit(dev);
	int part = sdpart(dev);
	struct sd_softc *sc;

	if (unit >= NSD || part > NPARTITIONS)
		return -1;
	sc = &sddrives[unit];
	if (!sc->ready)
		return -1;
	return (int)sc->part[part].dp_size;
}

int
sdioctl(dev_t dev, u_long cmd, caddr_t data, int flag, struct proc *p)
{
	int unit = sdunit(dev);
	int part = sdpart(dev);
	struct sd_softc *sc;
	int error;

	(void)flag;
	if (unit >= NSD || part > NPARTITIONS)
		return ENXIO;
	sc = &sddrives[unit];

	switch (cmd) {
	case DIOCGETPART:
		if (!sc->ready)
			return ENXIO;
		*(struct diskpart *)data = sc->part[part];
		return 0;

	case SDIOC_REPROBE:
		if (unit == 0 && !sc->is_mock) {
			struct ulpi_msc_info info;
			(void)ulpi_msc_rescan();
			if (ulpi_msc_get_info(0, &info) != 0) {
				sc->ready = 0;
				sc->attached = 0;
				return ENXIO;
			}
			if (!sc->ready || info.dev_idx != sc->msc.dev_idx) {
				if (sd_attach_unit(0) != 0)
					return ENXIO;
				return 0;
			}
		}
		if (!sc->ready)
			return ENXIO;
		sd_read_label(unit, sc);
		return 0;

	case SDIOC_MOCK_ATTACH: {
		u_int32_t sz = *(u_int32_t *)data;
		error = suser(p->p_ucred, &p->p_acflag);
		if (error)
			return error;
		if (unit != 1 || sc->attached)
			return EBUSY;
		if (sz < 65536u || sz > 2097152u || (sz & (SECTSIZE - 1u)) != 0u)
			return EINVAL;
		sc->mock_buf = (u_int8_t *)malloc(sz, M_DEVBUF, M_WAITOK);
		if (!sc->mock_buf)
			return ENOMEM;
		bzero(sc->mock_buf, sz);
		sc->mock_bytes = sz;
		sc->is_mock = 1;
		if (sd_probe_unit(unit) != 0) {
			free(sc->mock_buf, M_DEVBUF);
			bzero(sc, sizeof(*sc));
			return EIO;
		}
		return 0;
	}

	case SDIOC_MOCK_DETACH:
		error = suser(p->p_ucred, &p->p_acflag);
		if (error)
			return error;
		if (unit != 1 || !sc->is_mock)
			return EINVAL;
		if (sc->mock_buf)
			free(sc->mock_buf, M_DEVBUF);
		bzero(sc, sizeof(*sc));
		return 0;

	default:
		return ENOTTY;
	}
}

int
sddump(dev_t dev)
{
	(void)dev;
	return ENXIO;
}

int
sdread(dev_t dev, struct uio *uio, int flags)
{
	(void)flags;
	return physio(sdstrategy, NULL, dev, B_READ, minphys, uio);
}

int
sdwrite(dev_t dev, struct uio *uio, int flags)
{
	(void)flags;
	return physio(sdstrategy, NULL, dev, B_WRITE, minphys, uio);
}

#endif /* NSD > 0 */
