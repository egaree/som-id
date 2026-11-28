# Module identification EEPROM — schema v1.0

Every system-on-module of the family (SODIMM 260-pin and SMARC 2.1) carries
an identification EEPROM that says **what the module is and which unit it
is**: product code, hardware revision, variant, serial number, the MAC
addresses of its Ethernet ports, and the few values the SPL needs before
DRAM is up.

The device tree in the module's boot image is the only source of truth about
peripherals. The EEPROM does not describe hardware.

## Hardware

- I2C0, 7-bit address `0x50`, 24C02 or larger, 4.7 kΩ pull-ups on the module.
- The record is written once in production and then write-protected through
  the WP pin. Test, repair and update history lives in the production
  database, indexed by serial number.

### Recommendations (not normative)

- Treat address `0x50` on I2C0 as reserved when I2C0 reaches the connector:
  a carrier should not place another device there (DDC/EDID, SFP modules,
  carrier EEPROMs).
- Pull WP up on the module and pull it low only through a test pad during
  programming. A SoC GPIO on WP would let software unlock the EEPROM.

## Layout (64 bytes)

| Offset | Size | Field | Encoding | Notes |
|---|---|---|---|---|
| 0x00 | 4 | Magic | ASCII `"SMID"` = `53 4D 49 44` | **fixed in every version**; compared byte by byte |
| 0x04 | 1 | Schema version | high nibble major, low nibble minor | **fixed**; `0x10` = 1.0 |
| 0x05 | 1 | Hardware revision | uint8 | **fixed**; 1–254 |
| 0x06 | 2 | Product code | uint16 LE | **fixed**; `0x0000` and `0xFFFF` invalid; one range per family |
| 0x08 | 1 | Variant | uint8 | **fixed**; `0x00` = base variant; never used for RAM size |
| 0x09 | 1 | DDR configuration | uint8, index into the product's table | **fixed**; `0x00` = not used |
| 0x0A | 2 | RAM | uint16 LE, MiB | **fixed**; declared size, compared with the detected one |
| 0x0C | 4 | Header reserved | `0x00` | **fixed** |
| 0x10 | 6 | MAC ETH0 | 6 bytes, network order | `FF:FF:FF:FF:FF:FF` = port absent |
| 0x16 | 6 | MAC ETH1 | 6 bytes, network order | as ETH0; no contiguity with ETH0 assumed |
| 0x1C | 12 | Serial number | ASCII `0-9A-Z`, no terminator | `PPYYWWNNNNNC`, same as label and QR code |
| 0x28 | 22 | Reserved | `0x00` | future fields (minor versions): `0x00` = absent |
| 0x3E | 2 | CRC16 | uint16 LE | **fixed**; CRC-16/CCITT-FALSE over `0x00–0x3D` |
| 0x40 | 192 | Unused | `0xFF` | outside the CRC |

"Fixed" means that position and meaning never change in any major version.
The SPL reads only the header (`0x00–0x0F`) and the CRC, so it keeps working
with a major version it does not know.

## Encodings

- **Multi-byte integers** are little-endian.
- **Magic**: compared as a 4-byte sequence, never as a `uint32`.
- **Version**: a new minor version only adds fields in reserved bytes, with
  `0x00` meaning "absent". A new major version may change `0x10–0x3D`.
- **MAC addresses** are stored in the order they go on the wire, an
  exception to the little-endian rule. A slot is valid when it is unicast
  and not all zero; `FF:FF:FF:FF:FF:FF` means the port is absent. The
  locally administered bit is a production error (addresses come from an
  IEEE block owned by the manufacturer) but is accepted for prototypes.
- **Serial number** `PPYYWWNNNNNC`:
  - `PP`: plant or EMS supplier, two letters A–Z except I and O;
  - `YYWW`: ISO 8601 year and week;
  - `NNNNN`: progressive number within the week, 00001–99999;
  - `C`: Luhn mod 36 check character over the first 11 characters, with
    alphabet `0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ`.

  Only `0-9A-Z` is allowed, so the serial fits the QR alphanumeric mode.
  Serials are unique across all products. Example: `MA264800017C`.
- **CRC16**: CRC-16/CCITT-FALSE (also known as CRC-16/IBM-3740):
  polynomial `0x1021` not reflected, initial value `0xFFFF`, final XOR
  `0x0000`. Check value over `"123456789"`: `0x29B1`. It covers `0x00–0x3D`
  and is stored little-endian at `0x3E`.

## Record status

Checks run in this order: read → blank → magic → CRC → major version →
fields.

| Status | When |
|---|---|
| `absent` | the EEPROM cannot be read (NACK, missing device, short read) |
| `blank` | all 64 bytes are `0xFF` |
| `badmagic` | the first 4 bytes are not `SMID` |
| `badcrc` | computed CRC differs from the stored one |
| `badversion` | major version is not 1; only the header fields `0x00–0x0F` may be used |
| `ok` | everything else; invalid fields are reported separately and do not change the status |

`ok` with a minor version above 0 is normal: the known fields are read.

## Invalid fields

With status `ok` (or `badversion`, for header fields only) each field is
checked on its own:

| Field | Invalid when |
|---|---|
| product | `0x0000` or `0xFFFF` |
| rev | `0` or `255` |
| ram_mib | `0` |
| mac0, mac1 | multicast or all zero (`FF…FF` is "absent", not invalid); locally administered, unless the reader accepts it |
| serial | characters outside `0-9A-Z`, `PP` with digits, I or O, week outside 01–53, `NNNNN` = `00000`, wrong check character |
| reserved | header reserved bytes `0x0C–0x0F` not zero; with minor version 0, any of `0x28–0x3D` not zero |

Which ports a product must have is not the parser's business: the device
tree (bootloader) or the production test script, which knows the product,
decides that.

## Reader rules

- No field of a record whose status is not `ok` is ever used, except the
  header fields with `badversion`.
- U-Boot proper never blocks the boot because of the EEPROM: the device tree
  does not depend on it. It sets `ethaddr` from ETH0, `eth1addr` from ETH1
  (each only if valid) and `serial#`, and passes the MACs to Linux through
  `local-mac-address`.
- Linux does not read MACs from the EEPROM through `nvmem-cells`: nvmem does
  not check magic or CRC, and the cells would only matter exactly when the
  bootloader rejected the record.
- The SPL reads the EEPROM only for products with more than one DDR
  configuration. On a bad record it falls back to the image's default
  configuration, verified with a memory size probe; it stops only if no
  entry of the table passes the probe, or if the product code is not the one
  the image was built for.
- A DDR configuration index is meaningful only within its product code and
  never changes meaning. A different RAM size is never a variant.
- RAM declared vs detected is compared by the SPL and the bootloader. From
  Linux, `MemTotal` is always below the physical size.

## MAC address source

- Addresses come from an IEEE MA-S block owned by the manufacturer (4096
  addresses; only populated ports consume them). Beyond about 2000 two-port
  modules, an MA-M block is the next step.
- The production database assigns them with a uniqueness constraint. A MAC
  is never derived from the serial number and never reused, not even from
  scrapped boards.
- Two consecutive addresses may be assigned to a module for convenience, but
  no reader may assume it.
