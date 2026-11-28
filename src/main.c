/* SPDX-License-Identifier: MIT */
/*
 * Copyright (c) 2026 Walter Dal Mut
 *
 * som-id — read, verify and write the module identification record.
 *
 *   som-id [-d PATH] show
 *   som-id [-d PATH] verify [--allow-local]
 *   som-id [-d PATH] write --product N --rev N --ram MIB --serial S
 *                          [--variant N] [--ddr N] [--mac0 MAC] [--mac1 MAC]
 *                          [--allow-local] [--force]
 *   som-id serial PPYYWWNNNNN
 *
 * Exit status: 0 success; 1 invalid record (verify), EEPROM not blank
 * without --force, write failed or read-back differs (write); 2 usage
 * error, invalid argument, EEPROM unreadable.
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "som_id.h"

#define DEFAULT_PATH "/sys/bus/i2c/devices/0-0050/eeprom"

enum { EXIT_INVALID = 1, EXIT_USAGE = 2 };

static const char *path = DEFAULT_PATH;

static void usage(void)
{
	fprintf(stderr,
		"usage: som-id [-d PATH] show\n"
		"       som-id [-d PATH] verify [--allow-local]\n"
		"       som-id [-d PATH] write --product N --rev N --ram MIB --serial S\n"
		"                              [--variant N] [--ddr N] [--mac0 MAC] [--mac1 MAC]\n"
		"                              [--allow-local] [--force]\n"
		"       som-id serial PPYYWWNNNNN\n"
		"default PATH: " DEFAULT_PATH "\n");
}

/* Read the first SOM_ID_SIZE bytes; 0 on success, -1 (message printed). */
static int read_record(uint8_t buf[SOM_ID_SIZE])
{
	ssize_t n;
	int fd = open(path, O_RDONLY);

	if (fd < 0) {
		fprintf(stderr, "som-id: cannot open %s: %s\n", path, strerror(errno));
		return -1;
	}
	n = pread(fd, buf, SOM_ID_SIZE, 0);
	close(fd);
	if (n != SOM_ID_SIZE) {
		fprintf(stderr, "som-id: cannot read %d bytes from %s: %s\n", SOM_ID_SIZE,
			path, n < 0 ? strerror(errno) : "file too short");
		return -1;
	}
	return 0;
}

static void print_mac(const char *key, const uint8_t mac[6])
{
	if (som_id_mac_absent(mac))
		printf("%s=none\n", key);
	else
		printf("%s=%02x:%02x:%02x:%02x:%02x:%02x\n", key,
		       mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

static void print_invalid(unsigned inv)
{
	static const struct { unsigned bit; const char *name; } fields[] = {
		{ SOM_ID_INV_PRODUCT,  "product" },
		{ SOM_ID_INV_REV,      "rev" },
		{ SOM_ID_INV_RAM,      "ram_mib" },
		{ SOM_ID_INV_MAC0,     "mac0" },
		{ SOM_ID_INV_MAC1,     "mac1" },
		{ SOM_ID_INV_SERIAL,   "serial" },
		{ SOM_ID_INV_RESERVED, "reserved" },
	};
	const char *sep = "";
	size_t i;

	printf("invalid=");
	for (i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
		if (!(inv & fields[i].bit))
			continue;
		printf("%s%s", sep, fields[i].name);
		fprintf(stderr, "som-id: invalid field: %s\n", fields[i].name);
		sep = ",";
	}
	printf("\n");
}

/* Print the record; returns the exit status for verify. */
static int show(int allow_local)
{
	uint8_t buf[SOM_ID_SIZE];
	struct som_id id;
	enum som_id_status st;
	unsigned inv;
	int i;

	if (read_record(buf)) {
		printf("status=absent\n");
		return EXIT_USAGE;
	}
	st = som_id_parse(buf, &id);
	printf("status=%s\n", som_id_status_name(st));
	if (st != SOM_ID_OK && st != SOM_ID_BADVERSION)
		return EXIT_INVALID;

	printf("version=%u.%u\n", id.version >> 4, id.version & 0x0f);
	printf("product=0x%04x\n", id.product);
	printf("rev=%u\n", id.rev);
	printf("variant=%u\n", id.variant);
	printf("ddr=%u\n", id.ddr);
	printf("ram_mib=%u\n", id.ram_mib);
	if (st == SOM_ID_OK) {
		print_mac("mac0", id.mac[0]);
		print_mac("mac1", id.mac[1]);
		for (i = 0; id.serial[i]; i++)
			if (id.serial[i] < 0x20 || id.serial[i] > 0x7e)
				id.serial[i] = '?';
		printf("serial=%s\n", id.serial);
	}
	inv = som_id_invalid(buf, &id, st, allow_local);
	print_invalid(inv);
	return (st == SOM_ID_OK && !inv) ? 0 : EXIT_INVALID;
}

/*
 * Decimal, or hexadecimal with a 0x prefix. Never octal: a test script that
 * zero-pads values ("010") must not write 8. No sign, no blanks.
 */
static int parse_num(const char *name, const char *s, unsigned long min,
		     unsigned long max, unsigned long *out)
{
	int base = 10;
	const char *p = s;
	char *end;

	if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
		base = 16;
		p += 2;
	}
	errno = 0;
	*out = strtoul(p, &end, base);
	if (!isxdigit((unsigned char)*p) || *end || errno || *out < min || *out > max) {
		fprintf(stderr, "som-id: --%s: '%s' is not a number in %lu..%lu "
			"(decimal or 0x hexadecimal)\n", name, s, min, max);
		return -1;
	}
	return 0;
}

static int hexval(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	c = (char)tolower((unsigned char)c);
	return (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
}

static int parse_mac(const char *name, const char *s, int allow_local, uint8_t mac[6])
{
	int i;

	if (strlen(s) != 17)
		goto bad;
	for (i = 0; i < 6; i++) {
		int hi = hexval(s[3 * i]), lo = hexval(s[3 * i + 1]);

		if (hi < 0 || lo < 0 || (i < 5 && s[3 * i + 2] != ':'))
			goto bad;
		mac[i] = (uint8_t)(hi << 4 | lo);
	}
	if (!som_id_mac_valid(mac)) {
		fprintf(stderr, "som-id: --%s: %s is multicast or all zero\n", name, s);
		return -1;
	}
	if (som_id_mac_local(mac) && !allow_local) {
		fprintf(stderr, "som-id: --%s: %s is locally administered "
			"(use --allow-local for prototypes)\n", name, s);
		return -1;
	}
	return 0;
bad:
	fprintf(stderr, "som-id: --%s: '%s' is not xx:xx:xx:xx:xx:xx\n", name, s);
	return -1;
}

static int wp_error(void)
{
	fprintf(stderr, "som-id: write rejected by the EEPROM: is the WP pin high? (%s)\n",
		strerror(errno));
	return EXIT_INVALID;
}

static int cmd_write(int argc, char **argv)
{
	enum { O_PRODUCT = 256, O_REV, O_RAM, O_SERIAL, O_VARIANT, O_DDR,
	       O_MAC0, O_MAC1, O_ALLOW_LOCAL, O_FORCE };
	static const struct option opts[] = {
		{ "product",     required_argument, NULL, O_PRODUCT },
		{ "rev",         required_argument, NULL, O_REV },
		{ "ram",         required_argument, NULL, O_RAM },
		{ "serial",      required_argument, NULL, O_SERIAL },
		{ "variant",     required_argument, NULL, O_VARIANT },
		{ "ddr",         required_argument, NULL, O_DDR },
		{ "mac0",        required_argument, NULL, O_MAC0 },
		{ "mac1",        required_argument, NULL, O_MAC1 },
		{ "allow-local", no_argument,       NULL, O_ALLOW_LOCAL },
		{ "force",       no_argument,       NULL, O_FORCE },
		{ NULL, 0, NULL, 0 },
	};
	const char *product = NULL, *rev = NULL, *ram = NULL, *serial = NULL;
	const char *variant = "0", *ddr = "0", *mac0 = NULL, *mac1 = NULL;
	int allow_local = 0, force = 0, c, fd;
	unsigned long v;
	struct som_id id;
	uint8_t buf[SOM_ID_SIZE], back[SOM_ID_SIZE];
	size_t i;

	optind = 1;
	while ((c = getopt_long(argc, argv, "", opts, NULL)) != -1) {
		switch (c) {
		case O_PRODUCT:     product = optarg; break;
		case O_REV:         rev = optarg; break;
		case O_RAM:         ram = optarg; break;
		case O_SERIAL:      serial = optarg; break;
		case O_VARIANT:     variant = optarg; break;
		case O_DDR:         ddr = optarg; break;
		case O_MAC0:        mac0 = optarg; break;
		case O_MAC1:        mac1 = optarg; break;
		case O_ALLOW_LOCAL: allow_local = 1; break;
		case O_FORCE:       force = 1; break;
		default:            usage(); return EXIT_USAGE;
		}
	}
	if (optind != argc || !product || !rev || !ram || !serial) {
		fprintf(stderr, "som-id: write needs --product, --rev, --ram and --serial\n");
		usage();
		return EXIT_USAGE;
	}

	memset(&id, 0, sizeof(id));
	id.version = SOM_ID_VERSION;
	if (parse_num("product", product, 1, 0xfffe, &v))
		return EXIT_USAGE;
	id.product = (uint16_t)v;
	if (parse_num("rev", rev, 1, 254, &v))
		return EXIT_USAGE;
	id.rev = (uint8_t)v;
	if (parse_num("ram", ram, 1, 65535, &v))
		return EXIT_USAGE;
	id.ram_mib = (uint16_t)v;
	if (parse_num("variant", variant, 0, 255, &v))
		return EXIT_USAGE;
	id.variant = (uint8_t)v;
	if (parse_num("ddr", ddr, 0, 255, &v))
		return EXIT_USAGE;
	id.ddr = (uint8_t)v;
	if (strlen(serial) != 12 || !som_id_serial_valid(serial)) {
		fprintf(stderr, "som-id: --serial: '%s' is not a valid PPYYWWNNNNNC serial\n", serial);
		return EXIT_USAGE;
	}
	memcpy(id.serial, serial, 13);
	memset(id.mac, 0xff, sizeof(id.mac));
	if (mac0 && parse_mac("mac0", mac0, allow_local, id.mac[0]))
		return EXIT_USAGE;
	if (mac1 && parse_mac("mac1", mac1, allow_local, id.mac[1]))
		return EXIT_USAGE;
	som_id_build(&id, buf);

	fd = open(path, O_RDWR);
	if (fd < 0) {
		if (errno == EACCES || errno == EROFS || errno == EPERM)
			return wp_error();
		fprintf(stderr, "som-id: cannot open %s: %s\n", path, strerror(errno));
		return EXIT_USAGE;
	}
	if (pread(fd, back, SOM_ID_SIZE, 0) != SOM_ID_SIZE) {
		fprintf(stderr, "som-id: cannot read %d bytes from %s\n", SOM_ID_SIZE, path);
		close(fd);
		return EXIT_USAGE;
	}
	for (i = 0; i < SOM_ID_SIZE && back[i] == 0xff; i++)
		;
	if (i != SOM_ID_SIZE && !force) {
		struct som_id old;

		fprintf(stderr, "som-id: the EEPROM is not blank (status=%s): "
			"use --force to overwrite it\n",
			som_id_status_name(som_id_parse(back, &old)));
		close(fd);
		return EXIT_INVALID;
	}
	if (pwrite(fd, buf, SOM_ID_SIZE, 0) != SOM_ID_SIZE) {
		int rc = wp_error();

		close(fd);
		return rc;
	}
	if (close(fd))
		return wp_error();

	if (read_record(back))
		return EXIT_INVALID;
	if (memcmp(buf, back, SOM_ID_SIZE)) {
		fprintf(stderr, "som-id: read-back differs from what was written: "
			"is the WP pin high?\n");
		return EXIT_INVALID;
	}
	printf("som-id: record written and verified\n");
	return 0;
}

static int cmd_verify(int argc, char **argv)
{
	static const struct option opts[] = {
		{ "allow-local", no_argument, NULL, 'l' },
		{ NULL, 0, NULL, 0 },
	};
	int allow_local = 0, c;

	optind = 1;
	while ((c = getopt_long(argc, argv, "", opts, NULL)) != -1) {
		if (c != 'l') {
			usage();
			return EXIT_USAGE;
		}
		allow_local = 1;
	}
	if (optind != argc) {
		usage();
		return EXIT_USAGE;
	}
	return show(allow_local);
}

static int cmd_serial(int argc, char **argv)
{
	char s[13];

	if (argc != 2 || strlen(argv[1]) != 11) {
		fprintf(stderr, "som-id: serial needs the first 11 characters (PPYYWWNNNNN)\n");
		return EXIT_USAGE;
	}
	memcpy(s, argv[1], 11);
	s[11] = som_id_serial_check(s);
	s[12] = '\0';
	if (!som_id_serial_valid(s)) {
		fprintf(stderr, "som-id: '%s' is not a valid PPYYWWNNNNN prefix\n", argv[1]);
		return EXIT_USAGE;
	}
	printf("%s\n", s);
	return 0;
}

int main(int argc, char **argv)
{
	int c;

	while ((c = getopt(argc, argv, "+d:h")) != -1) {
		switch (c) {
		case 'd':
			path = optarg;
			break;
		case 'h':
			usage();
			return 0;
		default:
			usage();
			return EXIT_USAGE;
		}
	}
	argc -= optind;
	argv += optind;
	if (argc < 1) {
		usage();
		return EXIT_USAGE;
	}

	if (!strcmp(argv[0], "show")) {
		if (argc != 1) {
			usage();
			return EXIT_USAGE;
		}
		/* show succeeds whenever the EEPROM could be read */
		return show(0) == EXIT_USAGE ? EXIT_USAGE : 0;
	}
	if (!strcmp(argv[0], "verify"))
		return cmd_verify(argc, argv);
	if (!strcmp(argv[0], "write"))
		return cmd_write(argc, argv);
	if (!strcmp(argv[0], "serial"))
		return cmd_serial(argc, argv);

	fprintf(stderr, "som-id: unknown command '%s'\n", argv[0]);
	usage();
	return EXIT_USAGE;
}
