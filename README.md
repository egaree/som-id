# som-id

Read, verify and write the 64-byte identification record stored in the
EEPROM of a system-on-module: product code, hardware revision, variant,
serial number, Ethernet MAC addresses and DDR configuration. The record
format is specified in [SPEC.md](SPEC.md) (schema v1.0).

The repository has two parts:

- `src/som_id.c`, `src/som_id.h`: the parser. It depends only on
  `<stdint.h>`, `<stddef.h>` and `<string.h>` and accesses the record byte by
  byte, so it can be copied as it is into a bootloader (U-Boot, SPL).
- `src/main.c`: the `som-id` command-line tool, for production and
  diagnostics under Linux.

## Build

```sh
make                                  # builds som-id
make check                            # unit tests + CLI tests
make CC=aarch64-linux-gnu-gcc         # cross build
make DESTDIR=/tmp/root PREFIX=/usr install
```

The Makefile honours `CC`, `CFLAGS`, `LDFLAGS`, `DESTDIR` and `PREFIX`, so it
works the same from Buildroot, Yocto or by hand. `make check` needs bash and
Python 3 on the machine running the tests, not on the target.

The CLI tests run on already-built binaries, so they also work on a
cross-built tool under qemu-user:

```sh
make CC=arm-linux-gnueabi-gcc CFLAGS="-O2 -march=armv5te -marm" LDFLAGS=-static som-id tests/test
./tests/test-cli.sh .
```

### Architectures tested in CI

| Architecture | Compiler | Tests |
|---|---|---|
| x86_64 | gcc, clang | native |
| armv5 (ARM926) | `arm-linux-gnueabi-gcc -march=armv5te -marm` | qemu-user |
| armv7 | `arm-linux-gnueabihf-gcc` | qemu-user |
| arm64 | `aarch64-linux-gnu-gcc` | qemu-user |

## Usage

```
som-id [-d PATH] show
som-id [-d PATH] verify [--allow-local]
som-id [-d PATH] write --product N --rev N --ram MIB --serial S
                       [--variant N] [--ddr N] [--mac0 MAC] [--mac1 MAC]
                       [--allow-local] [--force]
som-id serial PPYYWWNNNNN
```

`-d` selects the EEPROM file, by default
`/sys/bus/i2c/devices/0-0050/eeprom` (Linux `at24` driver). Any file of at
least 64 bytes works.

- `show` prints one `key=value` line per field:

  ```
  status=ok
  version=1.0
  product=0x0001
  rev=1
  variant=0
  ddr=0
  ram_mib=64
  mac0=00:11:22:33:44:55
  mac1=none
  serial=MA264800017C
  invalid=
  ```

  `status` is `ok`, `blank`, `badmagic`, `badcrc`, `badversion` or
  `absent`. Unless the record is `ok`, only `status` is printed (plus the
  header fields for `badversion`). `invalid` lists the fields that fail the
  checks of SPEC.md, comma-separated.
- `verify` prints the same and exits 0 only if the record is `ok` and no
  field is invalid. A locally administered MAC is invalid unless
  `--allow-local` is given: a production station that does not pass it
  rejects prototype addresses.
- `write` builds the record, refuses to overwrite an EEPROM that is not
  blank unless `--force` is given, writes the 64 bytes, reads them back and
  compares. A port without `--macN` is stored as absent. Numbers are decimal
  (leading zeros allowed, never octal) or `0x` hexadecimal.
- `serial` prints a serial number completed with its check character.

Example, with locally administered prototype addresses (in production the
addresses come from your IEEE block and `--allow-local` is not used):

```sh
som-id write --product 0x0001 --rev 1 --ram 64 \
  --serial "$(som-id serial MA264800017)" \
  --mac0 02:00:00:00:00:01 --mac1 02:00:00:00:00:02 --allow-local
som-id verify --allow-local
```

### Exit status

| Code | Meaning |
|---|---|
| 0 | success |
| 1 | invalid record (`verify`); EEPROM not blank without `--force`, write rejected or read-back differs (`write`) |
| 2 | usage error, invalid argument, EEPROM unreadable |

If `write` fails with "write rejected by the EEPROM" or "read-back differs", check the WP pin first.

## License

MIT, see [LICENSE](LICENSE).
