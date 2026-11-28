/* SPDX-License-Identifier: MIT */
/*
 * Copyright (c) 2026 Walter Dal Mut
 *
 * Unit tests for the som_id parser. Exit status 1 if any check fails.
 */
#include <stdio.h>
#include <string.h>

#include "../src/som_id.h"

static int failures;

#define CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("%s:%d: FAIL: %s\n", __FILE__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static const uint8_t MAC_A[6]     = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 };
static const uint8_t MAC_NONE[6]  = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
static const uint8_t MAC_ZERO[6]  = { 0 };
static const uint8_t MAC_MCAST[6] = { 0x01, 0x00, 0x5e, 0x00, 0x00, 0x01 };
static const uint8_t MAC_LOCAL[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 };

/* serial = 11 characters + their computed check character */
static void complete(char out[13], const char *s11)
{
	memcpy(out, s11, 11);
	out[11] = som_id_serial_check(s11);
	out[12] = '\0';
}

static void reference(struct som_id *id)
{
	memset(id, 0, sizeof(*id));
	id->version = 0x10;
	id->rev = 1;
	id->product = 0x0001;
	id->ram_mib = 64;
	memcpy(id->mac[0], MAC_A, 6);
	memcpy(id->mac[1], MAC_NONE, 6);
	strcpy(id->serial, "MA264800017C");
}

static void recrc(uint8_t *buf)
{
	uint16_t crc = som_id_crc16(buf, 0x3e);

	buf[0x3e] = crc & 0xff;
	buf[0x3f] = crc >> 8;
}

static void test_crc(void)
{
	CHECK(som_id_crc16((const uint8_t *)"123456789", 9) == 0x29B1);
}

static void test_serial(void)
{
	char s[13];

	CHECK(som_id_serial_check("MA264800017") == 'C');
	CHECK(som_id_serial_valid("MA264800017C"));

	complete(s, "IA264800017");	/* I in PP */
	CHECK(!som_id_serial_valid(s));
	complete(s, "M1264800017");	/* digit in PP */
	CHECK(!som_id_serial_valid(s));
	complete(s, "MA265400017");	/* week 54 */
	CHECK(!som_id_serial_valid(s));
	complete(s, "MA260000017");	/* week 00 */
	CHECK(!som_id_serial_valid(s));
	complete(s, "MA264800000");	/* progressive 00000 */
	CHECK(!som_id_serial_valid(s));

	CHECK(!som_id_serial_valid("MA264800017D"));
	CHECK(!som_id_serial_valid("ma264800017c"));
	CHECK(som_id_serial_check("MA26480001a") == 0);
}

static void test_mac(void)
{
	CHECK(som_id_mac_absent(MAC_NONE));
	CHECK(!som_id_mac_valid(MAC_NONE));
	CHECK(!som_id_mac_valid(MAC_ZERO));
	CHECK(!som_id_mac_valid(MAC_MCAST));
	CHECK(som_id_mac_valid(MAC_A));
	CHECK(!som_id_mac_local(MAC_A));
	CHECK(!som_id_mac_absent(MAC_A));
	CHECK(som_id_mac_valid(MAC_LOCAL));
	CHECK(som_id_mac_local(MAC_LOCAL));
}

static void test_roundtrip(void)
{
	struct som_id in, out;
	uint8_t buf[SOM_ID_SIZE];

	reference(&in);
	som_id_build(&in, buf);
	CHECK(som_id_parse(buf, &out) == SOM_ID_OK);

	CHECK(out.version == in.version);
	CHECK(out.rev == in.rev);
	CHECK(out.product == in.product);
	CHECK(out.variant == in.variant);
	CHECK(out.ddr == in.ddr);
	CHECK(out.ram_mib == in.ram_mib);
	CHECK(memcmp(out.mac, in.mac, sizeof(in.mac)) == 0);
	CHECK(strcmp(out.serial, in.serial) == 0);

	CHECK(memcmp(buf, "SMID", 4) == 0);
	CHECK(buf[4] == 0x10);
	CHECK(buf[6] == 0x01 && buf[7] == 0x00);
	CHECK(buf[0x0A] == 64 && buf[0x0B] == 0);
	CHECK(memcmp(buf + 0x10, MAC_A, 6) == 0);
	CHECK(memcmp(buf + 0x16, MAC_NONE, 6) == 0);
	CHECK(memcmp(buf + 0x1C, "MA264800017C", 12) == 0);
	CHECK((buf[0x3E] | buf[0x3F] << 8) == som_id_crc16(buf, 0x3E));
	CHECK(som_id_invalid(buf, &out, SOM_ID_OK, 0) == 0);
}

static void test_status(void)
{
	struct som_id id, out;
	uint8_t buf[SOM_ID_SIZE];

	memset(buf, 0xff, sizeof(buf));
	CHECK(som_id_parse(buf, &out) == SOM_ID_BLANK);

	reference(&id);
	som_id_build(&id, buf);
	buf[0] = 'X';
	recrc(buf);
	CHECK(som_id_parse(buf, &out) == SOM_ID_BADMAGIC);

	som_id_build(&id, buf);
	buf[0x1C] ^= 1;
	CHECK(som_id_parse(buf, &out) == SOM_ID_BADCRC);

	som_id_build(&id, buf);
	buf[4] = 0x20;
	recrc(buf);
	CHECK(som_id_parse(buf, &out) == SOM_ID_BADVERSION);
	CHECK(out.product == 0x0001);

	som_id_build(&id, buf);
	buf[4] = 0x11;
	recrc(buf);
	CHECK(som_id_parse(buf, &out) == SOM_ID_OK);
}

/* build the reference record, apply one change, recompute the CRC, parse */
static unsigned invalid_after(void (*change)(struct som_id *, uint8_t *),
			      int allow_local)
{
	struct som_id id, out;
	uint8_t buf[SOM_ID_SIZE];
	enum som_id_status st;

	reference(&id);
	som_id_build(&id, buf);
	change(&id, buf);
	recrc(buf);
	st = som_id_parse(buf, &out);
	return som_id_invalid(buf, &out, st, allow_local);
}

static void ch_product0(struct som_id *i, uint8_t *b) { (void)i; b[6] = 0; b[7] = 0; }
static void ch_productF(struct som_id *i, uint8_t *b) { (void)i; b[6] = 0xff; b[7] = 0xff; }
static void ch_rev0(struct som_id *i, uint8_t *b) { (void)i; b[5] = 0; }
static void ch_rev255(struct som_id *i, uint8_t *b) { (void)i; b[5] = 255; }
static void ch_ram0(struct som_id *i, uint8_t *b) { (void)i; b[0x0A] = 0; b[0x0B] = 0; }
static void ch_mac0_mcast(struct som_id *i, uint8_t *b) { (void)i; memcpy(b + 0x10, MAC_MCAST, 6); }
static void ch_mac1_zero(struct som_id *i, uint8_t *b) { (void)i; memcpy(b + 0x16, MAC_ZERO, 6); }
static void ch_mac0_local(struct som_id *i, uint8_t *b) { (void)i; memcpy(b + 0x10, MAC_LOCAL, 6); }
static void ch_serial(struct som_id *i, uint8_t *b) { (void)i; b[0x27] = 'D'; }
static void ch_res_v10(struct som_id *i, uint8_t *b) { (void)i; b[0x30] = 1; }
static void ch_res_v11(struct som_id *i, uint8_t *b) { (void)i; b[4] = 0x11; b[0x30] = 1; }
static void ch_hres_v11(struct som_id *i, uint8_t *b) { (void)i; b[4] = 0x11; b[0x0D] = 1; }

static void test_invalid(void)
{
	CHECK(invalid_after(ch_product0, 0) == SOM_ID_INV_PRODUCT);
	CHECK(invalid_after(ch_productF, 0) == SOM_ID_INV_PRODUCT);
	CHECK(invalid_after(ch_rev0, 0) == SOM_ID_INV_REV);
	CHECK(invalid_after(ch_rev255, 0) == SOM_ID_INV_REV);
	CHECK(invalid_after(ch_ram0, 0) == SOM_ID_INV_RAM);
	CHECK(invalid_after(ch_mac0_mcast, 0) == SOM_ID_INV_MAC0);
	CHECK(invalid_after(ch_mac1_zero, 0) == SOM_ID_INV_MAC1);
	CHECK(invalid_after(ch_mac0_local, 0) == SOM_ID_INV_MAC0);
	CHECK(invalid_after(ch_mac0_local, 1) == 0);
	CHECK(invalid_after(ch_serial, 0) == SOM_ID_INV_SERIAL);
	CHECK(invalid_after(ch_res_v10, 0) == SOM_ID_INV_RESERVED);
	CHECK(invalid_after(ch_res_v11, 0) == 0);
	CHECK(invalid_after(ch_hres_v11, 0) == SOM_ID_INV_RESERVED);
}

static void test_status_name(void)
{
	CHECK(strcmp(som_id_status_name(SOM_ID_OK), "ok") == 0);
	CHECK(strcmp(som_id_status_name(SOM_ID_BLANK), "blank") == 0);
	CHECK(strcmp(som_id_status_name(SOM_ID_BADMAGIC), "badmagic") == 0);
	CHECK(strcmp(som_id_status_name(SOM_ID_BADCRC), "badcrc") == 0);
	CHECK(strcmp(som_id_status_name(SOM_ID_BADVERSION), "badversion") == 0);
}

int main(void)
{
	test_crc();
	test_serial();
	test_mac();
	test_roundtrip();
	test_status();
	test_invalid();
	test_status_name();

	if (failures) {
		printf("test: %d failure(s)\n", failures);
		return 1;
	}
	printf("test: all ok\n");
	return 0;
}
