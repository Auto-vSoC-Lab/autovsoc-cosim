# HSM / SIP register map (baseline)

Source of truth: `include/hsm_module.h`, `src/hsm_module.cpp`, `include/key_vault.h`;
QEMU end-to-end evidence: `tests/qtest/autovsoc-v1-test.c` (HSM and SystemC tests).
Device ID 1, MMIO window `0x2400_0000` size `0x1000`, IRQ wires 0 (done), 1 (error), 2 (alert).

## Registers

| Offset | Name | Access | Reset | Meaning / side effects |
|---:|---|---|---:|---|
| `0x00` | VERSION | RO | `0x00010000` | fixed; writes ignored |
| `0x04` | CAPABILITY | RO | see below | capability bits; writes ignored |
| `0x08` | CONTROL | RW | 0 | stored value; writing bit 1 sets `SECURITY_EVENT` bit 0 and latches `IRQ_STATUS` bit 2 |
| `0x0c` | STATUS | RO | 0 | bit 0 busy: set on command write, cleared before result publication |
| `0x10` | COMMAND | WO (with readback) | 0 | write triggers command execution; reads return last written command value |
| `0x14` | SRC_ADDR | RW | 0 | guest source address (32-bit) |
| `0x18` | DEST_ADDR | RW | 0 | guest destination address (32-bit) |
| `0x1c` | LENGTH | RW | 0 | operation length / size (operation-specific bounds) |
| `0x20` | KEY_SLOT | RW | 0 | Key Vault slot index 0..15 |
| `0x24` | ALGORITHM | RW | 0 | stored selector; not interpreted by current commands |
| `0x28` | RESULT_STATUS | RO | 0 | result code 0..6 of last command |
| `0x2c` | IRQ_STATUS | RO | 0 | bit 0 done, bit 1 error, bit 2 alert; latched |
| `0x30` | IRQ_ENABLE | RW | 0 | mask bits 0..2 (`val & 7`) |
| `0x34` | IRQ_CLEAR | W1C | 0 | write 1 clears matching `IRQ_STATUS` bit (bits 0..2); reads 0; clearing bit 2 also clears `SECURITY_EVENT` bit 0 |
| `0x38` | SECURITY_EVENT | RO | 0 | bit 0 latched security event |
| other | reserved | — | 0 | read 0, writes ignored |

Note: `0x10` is listed as WO/R because the current implementation stores `command_ = cmd` and reads it back.

## Capability bits (`0x04`)

| Bit | Mask | Meaning | Condition |
|---:|---:|---|---|
| 0 | `0x01` | SHA-256 | unconditional |
| 1 | `0x02` | HMAC-SHA256 | unconditional |
| 2 | `0x04` | AES-128-CTR | unconditional |
| 3 | `0x08` | AES-256-CTR | unconditional |
| 4 | `0x10` | AES-CMAC | unconditional |
| 5 | `0x20` | ECDSA P-256 verify | unconditional in the current build: `CryptoEngine::ecdsa_supported()` returns `true` (OpenSSL EC backend mandatory). The conditional capability-off path is not implemented/tested. |

QEMU qtest (SystemC path) asserts capability `& 0x1f == 0x1f` and `cap & 0x20` truthy in the current environment.

## Command IDs (`0x10`)

| ID | Command | Validation (in order) | Memory / computation | Failure result |
|---:|---|---|---|---|
| 1 | SHA-256 | `LENGTH` 1..4096 else `BAD_LEN` | read src; SHA-256; write 32 bytes to dest | `CRYPTO` on DMA/backend failure |
| 2 | HMAC-SHA256 | slot < 16 and valid else `BAD_SLOT`; `LENGTH` 1..4096 else `BAD_LEN` | key from slot; read src; HMAC-SHA256; write 32 bytes dest | `CRYPTO` |
| 3 | AES-CTR encrypt | slot < 16 and valid else `BAD_SLOT`; key length 16 or 32 else `BAD_LEN`; `LENGTH` 1..4096 else `BAD_LEN` | read src `LENGTH`; read 16-byte IV at `SRC_ADDR + LENGTH`; AES-CTR; write `LENGTH` bytes dest. Payload, IV (`SRC_ADDR + LENGTH + 16`), and destination ranges are validated in 64-bit before DMA; range overflow → `CRYPTO` | `CRYPTO` |
| 4 | AES-CTR decrypt | same as 3 | same primitive / layout as 3 | `CRYPTO` |
| 5 | AES-CMAC | slot < 16 and valid else `BAD_SLOT`; key length 16 or 32 else `BAD_LEN`; `LENGTH` 0..4096 else `BAD_LEN` | read src `LENGTH` (zero-length skips the source read and passes an empty message); AES-CMAC; write 16-byte tag dest | `CRYPTO` |
| 6 | ECDSA P-256 verify | unsupported → `UNSUPP`; slot < 16, valid, key length == 64 else `BAD_SLOT`; `LENGTH == 96` else `BAD_LEN` | slot holds 64-byte raw public key `X||Y`; read 96 bytes from src = 32-byte hash + 64-byte signature `r||s`; `DEST_ADDR` unused | invalid signature → `VERIFY`; DMA failure → `CRYPTO` |
| 7 | LOAD_KEY | slot < 16 else `BAD_SLOT`; `LENGTH` 1..64 else `BAD_LEN` | read `LENGTH` bytes from src into Key Vault slot | `CRYPTO` on read failure |
| other | — | — | — | `BAD_CMD` |

Limits: `kMaxBuf = 4096`; `KeyVault::kSlots = 16`; `KeyVault::kMaxKey = 64`.

## Result codes (`0x28`)

| Code | Name | Meaning |
|---:|---|---|
| 0 | `AUTOVSOC_SEC_RES_OK` | success; latches IRQ_STATUS bit 0 |
| 1 | `AUTOVSOC_SEC_RES_BAD_CMD` | unknown command |
| 2 | `AUTOVSOC_SEC_RES_BAD_SLOT` | slot out of range / unloaded / wrong slot key length |
| 3 | `AUTOVSOC_SEC_RES_BAD_LEN` | invalid length or AES key length |
| 4 | `AUTOVSOC_SEC_RES_CRYPTO` | DMA read/write failure or crypto backend failure |
| 5 | `AUTOVSOC_SEC_RES_VERIFY` | ECDSA signature verification failed |
| 6 | `AUTOVSOC_SEC_RES_UNSUPP` | unsupported algorithm/backend |

Non-OK results latch `IRQ_STATUS` bit 1. Result is published and busy STATUS bit 0 cleared before the
command returns to the caller (current synchronous implementation).

**IRQ latch retention:** starting a new COMMAND clears/sets the busy STATUS bit as defined (busy while running,
cleared before result publication) but does **not** clear latched `IRQ_STATUS`. Only `IRQ_CLEAR` (`0x34`) W1C or
reset clears `IRQ_STATUS`. A later error may therefore coexist with an uncleared prior DONE bit; the IRQ output is
the enabled OR of all latched bits.

## Reset

`HsmModule::reset()` clears CONTROL, STATUS, COMMAND, SRC/DEST/LENGTH/KEY_SLOT/ALGORITHM, RESULT_STATUS,
IRQ_STATUS, IRQ_ENABLE, SECURITY_EVENT and calls `KeyVault::zeroize()` (all slots invalid; key bytes cleansed with
`OPENSSL_cleanse`). Temporary key buffers in command paths are cleansed via an RAII guard.
QEMU qtest expectations: after SCP reset keys persist (QEMU does not send HSM reset for SCP domain);
after SECURE_RESET HSM volatile state and keys are cleared (command with old slot returns `BAD_SLOT = 2`).

## Known limitations (current implementation)

- All commands execute synchronously inside `write_reg(0x10)`; STATUS busy bit is not observable externally.
- No command-while-busy rejection path (single-threaded synchronous execution).
- ECDSA public key stored in Key Vault slot (64 bytes), not via a dedicated register.
- `CryptoEngine::ecdsa_supported()` unconditionally returns `true` in this build; capability bit 5 is always
  advertised. No capability-off path exists to test unless real backend detection is added.
- Engine wrapper `EngineResult::latency` metadata (`ShaEngine::block_latency` etc.) is computed by the engines but
  not consumed by HSM timing today.
