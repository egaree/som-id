/* SPDX-License-Identifier: MIT */
/*
 * Copyright (c) 2026 Walter Dal Mut
 *
 * som_id — encode, decode and check the 64-byte module identification
 * record (schema v1.0, see SPEC.md). Freestanding apart from <string.h>.
 */
#include <string.h>

#include "som_id.h"

/* record layout */
#define OFF_MAGIC     0x00
#define OFF_VERSION   0x04
#define OFF_REV       0x05
#define OFF_PRODUCT   0x06	/* uint16 LE */
#define OFF_VARIANT   0x08
#define OFF_DDR       0x09
#define OFF_RAM       0x0A	/* uint16 LE, MiB */
#define OFF_HRES      0x0C	/* 4 reserved header bytes */
#define OFF_MAC0      0x10
#define OFF_MAC1      0x16
#define OFF_SERIAL    0x1C
#define OFF_RES       0x28	/* 22 reserved bytes */
#define OFF_CRC       0x3E	/* uint16 LE over 0x00..0x3D */

#define LEN_HRES      4
#define LEN_RES       22
#define LEN_SERIAL    12

static const uint8_t magic[4] = { 'S', 'M', 'I', 'D' };
static const char alphabet[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";

static uint16_t get16(const uint8_t *p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = v & 0xff;
	p[1] = v >> 8;
}

uint16_t som_id_crc16(const uint8_t *buf, size_t len)
{
	uint16_t crc = 0xffff;
	size_t i;
	int bit;

	for (i = 0; i < len; i++) {
		crc ^= (uint16_t)(buf[i] << 8);
		for (bit = 0; bit < 8; bit++)
			crc = (crc & 0x8000) ? (uint16_t)(crc << 1) ^ 0x1021
					     : (uint16_t)(crc << 1);
	}
	return crc;
}

static void parse_header(const uint8_t *buf, struct som_id *out)
{
	out->version = buf[OFF_VERSION];
	out->rev     = buf[OFF_REV];
	out->product = get16(buf + OFF_PRODUCT);
	out->variant = buf[OFF_VARIANT];
	out->ddr     = buf[OFF_DDR];
	out->ram_mib = get16(buf + OFF_RAM);
}

enum som_id_status som_id_parse(const uint8_t buf[SOM_ID_SIZE], struct som_id *out)
{
	size_t i;

	memset(out, 0, sizeof(*out));

	for (i = 0; i < SOM_ID_SIZE && buf[i] == 0xff; i++)
		;
	if (i == SOM_ID_SIZE)
		return SOM_ID_BLANK;
	if (memcmp(buf + OFF_MAGIC, magic, sizeof(magic)))
		return SOM_ID_BADMAGIC;
	if (som_id_crc16(buf, OFF_CRC) != get16(buf + OFF_CRC))
		return SOM_ID_BADCRC;

	parse_header(buf, out);
	if ((out->version >> 4) != (SOM_ID_VERSION >> 4))
		return SOM_ID_BADVERSION;

	memcpy(out->mac[0], buf + OFF_MAC0, 6);
	memcpy(out->mac[1], buf + OFF_MAC1, 6);
	memcpy(out->serial, buf + OFF_SERIAL, LEN_SERIAL);
	out->serial[LEN_SERIAL] = '\0';
	return SOM_ID_OK;
}

void som_id_build(const struct som_id *in, uint8_t buf[SOM_ID_SIZE])
{
	memset(buf, 0, SOM_ID_SIZE);
	memcpy(buf + OFF_MAGIC, magic, sizeof(magic));
	buf[OFF_VERSION] = in->version;
	buf[OFF_REV]     = in->rev;
	put16(buf + OFF_PRODUCT, in->product);
	buf[OFF_VARIANT] = in->variant;
	buf[OFF_DDR]     = in->ddr;
	put16(buf + OFF_RAM, in->ram_mib);
	memcpy(buf + OFF_MAC0, in->mac[0], 6);
	memcpy(buf + OFF_MAC1, in->mac[1], 6);
	memcpy(buf + OFF_SERIAL, in->serial, LEN_SERIAL);
	put16(buf + OFF_CRC, som_id_crc16(buf, OFF_CRC));
}

static int all_zero(const uint8_t *p, size_t len)
{
	while (len--)
		if (*p++)
			return 0;
	return 1;
}

int som_id_mac_absent(const uint8_t mac[6])
{
	static const uint8_t none[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

	return !memcmp(mac, none, 6);
}

int som_id_mac_valid(const uint8_t mac[6])
{
	return !(mac[0] & 0x01) && !all_zero(mac, 6);
}

int som_id_mac_local(const uint8_t mac[6])
{
	return (mac[0] & 0x02) != 0;
}

static int index_of(char c)
{
	const char *p;

	if (c == '\0')
		return -1;
	p = strchr(alphabet, c);
	return p ? (int)(p - alphabet) : -1;
}

char som_id_serial_check(const char *s11)
{
	int factor = 2, sum = 0, i;

	for (i = 10; i >= 0; i--) {
		int cp = index_of(s11[i]);
		int addend;

		if (cp < 0)
			return 0;
		addend = factor * cp;
		factor = (factor == 2) ? 1 : 2;
		sum += addend / 36 + addend % 36;
	}
	return alphabet[(36 - sum % 36) % 36];
}

static int is_digit(char c)
{
	return c >= '0' && c <= '9';
}

static int is_plant_letter(char c)
{
	return c >= 'A' && c <= 'Z' && c != 'I' && c != 'O';
}

int som_id_serial_valid(const char *s)
{
	int i, week;

	for (i = 0; i < LEN_SERIAL; i++)
		if (index_of(s[i]) < 0)
			return 0;
	if (!is_plant_letter(s[0]) || !is_plant_letter(s[1]))
		return 0;
	for (i = 2; i < 11; i++)
		if (!is_digit(s[i]))
			return 0;
	week = (s[4] - '0') * 10 + (s[5] - '0');
	if (week < 1 || week > 53)
		return 0;
	if (!memcmp(s + 6, "00000", 5))
		return 0;
	return som_id_serial_check(s) == s[11];
}

static int mac_bad(const uint8_t mac[6], int allow_local)
{
	if (som_id_mac_absent(mac))
		return 0;
	if (!som_id_mac_valid(mac))
		return 1;
	return som_id_mac_local(mac) && !allow_local;
}

unsigned som_id_invalid(const uint8_t buf[SOM_ID_SIZE], const struct som_id *id,
			enum som_id_status st, int allow_local)
{
	unsigned inv = 0;

	if (st != SOM_ID_OK && st != SOM_ID_BADVERSION)
		return 0;

	if (id->product == 0x0000 || id->product == 0xffff)
		inv |= SOM_ID_INV_PRODUCT;
	if (id->rev == 0 || id->rev == 255)
		inv |= SOM_ID_INV_REV;
	if (id->ram_mib == 0)
		inv |= SOM_ID_INV_RAM;
	if (!all_zero(buf + OFF_HRES, LEN_HRES))
		inv |= SOM_ID_INV_RESERVED;

	if (st == SOM_ID_BADVERSION)
		return inv;

	if (mac_bad(id->mac[0], allow_local))
		inv |= SOM_ID_INV_MAC0;
	if (mac_bad(id->mac[1], allow_local))
		inv |= SOM_ID_INV_MAC1;
	if (!som_id_serial_valid(id->serial))
		inv |= SOM_ID_INV_SERIAL;
	if ((id->version & 0x0f) == 0 && !all_zero(buf + OFF_RES, LEN_RES))
		inv |= SOM_ID_INV_RESERVED;
	return inv;
}

const char *som_id_status_name(enum som_id_status st)
{
	switch (st) {
	case SOM_ID_OK:		return "ok";
	case SOM_ID_BLANK:	return "blank";
	case SOM_ID_BADMAGIC:	return "badmagic";
	case SOM_ID_BADCRC:	return "badcrc";
	case SOM_ID_BADVERSION:	return "badversion";
	}
	return "unknown";
}
