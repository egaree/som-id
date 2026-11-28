/* SPDX-License-Identifier: MIT */
/*
 * Copyright (c) 2026 Walter Dal Mut
 *
 * som_id — the 64-byte module identification record (schema v1.0).
 * See SPEC.md for the layout and the reader rules.
 *
 * This file and som_id.c depend only on <stdint.h>, <stddef.h> and
 * <string.h>, so they can be dropped into a bootloader (U-Boot, SPL) as
 * they are. The record is always accessed byte by byte: no struct is ever
 * overlaid on the buffer, so the code does not depend on endianness or
 * alignment.
 */
#ifndef SOM_ID_H
#define SOM_ID_H

#include <stddef.h>
#include <stdint.h>

#define SOM_ID_SIZE     64
#define SOM_ID_VERSION  0x10	/* 1.0: major in the high nibble */

enum som_id_status {
	SOM_ID_OK,
	SOM_ID_BLANK,		/* all 64 bytes are 0xFF */
	SOM_ID_BADMAGIC,
	SOM_ID_BADCRC,
	SOM_ID_BADVERSION,	/* unknown major: only the header is usable */
};

/* bits returned by som_id_invalid() */
#define SOM_ID_INV_PRODUCT  (1u << 0)
#define SOM_ID_INV_REV      (1u << 1)
#define SOM_ID_INV_RAM      (1u << 2)
#define SOM_ID_INV_MAC0     (1u << 3)
#define SOM_ID_INV_MAC1     (1u << 4)
#define SOM_ID_INV_SERIAL   (1u << 5)
#define SOM_ID_INV_RESERVED (1u << 6)

struct som_id {
	uint8_t  version, rev, variant, ddr;
	uint16_t product, ram_mib;
	uint8_t  mac[2][6];
	char     serial[13];	/* 12 characters + '\0' */
};

/* CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, not reflected, xorout 0. */
uint16_t som_id_crc16(const uint8_t *buf, size_t len);

/*
 * Decode a record. With SOM_ID_OK every field of *out is filled; with
 * SOM_ID_BADVERSION only the header fields (version, rev, product, variant,
 * ddr, ram_mib); with any other status *out is left zeroed.
 */
enum som_id_status som_id_parse(const uint8_t buf[SOM_ID_SIZE], struct som_id *out);

/* Encode a record: reserved bytes are zeroed and the CRC is written. */
void som_id_build(const struct som_id *in, uint8_t buf[SOM_ID_SIZE]);

/*
 * Field-level checks on a record already parsed with status st (see the
 * "Invalid fields" table in SPEC.md). Returns a mask of SOM_ID_INV_* bits,
 * 0 when every field is valid. A MAC with the locally administered bit is
 * invalid unless allow_local is non-zero.
 */
unsigned som_id_invalid(const uint8_t buf[SOM_ID_SIZE], const struct som_id *id,
			enum som_id_status st, int allow_local);

/* Luhn mod 36 check character of the first 11 serial characters, 0 if one
 * of them is outside 0-9A-Z. */
char som_id_serial_check(const char *s11);

/* Non-zero if s12 is a valid 12-character serial PPYYWWNNNNNC. */
int som_id_serial_valid(const char *s12);

int som_id_mac_absent(const uint8_t mac[6]);	/* FF:FF:FF:FF:FF:FF */
int som_id_mac_valid(const uint8_t mac[6]);	/* unicast and not all zero */
int som_id_mac_local(const uint8_t mac[6]);	/* locally administered bit */

/* "ok", "blank", "badmagic", "badcrc", "badversion" */
const char *som_id_status_name(enum som_id_status st);

#endif /* SOM_ID_H */
