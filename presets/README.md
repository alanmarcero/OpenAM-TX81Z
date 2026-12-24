# OpenAM-TX81Z Bundled Preset Banks

These `.syx` banks allow instant zero-ROM cold-boot playback through the built-in `TX81ZStandaloneEngine` (driving the same `YM2414` OPZ synthesis core) before a user supplies their own 64 KB TX81Z firmware EPROM. When a genuine TX81Z ROM is loaded, the plugin runs the authentic `HD63B03XP` firmware and serves all factory ROM voices (`A01–D32`) and performances (`PF01–PF24`) directly from ROM.

## Licensing Notice (Excluded from MPL-2.0)

The **MPL-2.0** source license in the repository root applies **only** to OpenAM-TX81Z's original source code. The third-party patch data contained in these `.syx` files (including original TX81Z factory voice/performance patches and 4-operator conversions derived from the original 1983 DX7 ROM cartridges) is **excluded from the MPL-2.0 license grant**. These files are provided solely for preservation, interoperability, and compatibility with real TX81Z hardware. No proprietary firmware EPROM binary is included in this repository.

## File Inventory

### Alan M Bank A (default startup bank)
| File | Format | Bytes | SHA-256 |
| --- | --- | ---: | --- |
| `Alan_M_TX81Z_Bank_A.syx` | 32-voice VMEM | 4,104 | `32c1645fc1f5e34b909499e4c507c8b704415fc28fb4944c99989771768aaadb` |

### TX81Z Factory Banks (extracted from `TX81Z-v1.6.bin`)
| File | Format | Bytes | SHA-256 |
| --- | --- | ---: | --- |
| `tx81z_factory_internal.syx` | 32-voice VMEM (`I01–I32`) | 4,104 | `ae3839481ae3996cd8f73cd075e42cbb372fd3facadfc580ed4c4a292d491d8f` |
| `tx81z_factory_bank_a.syx` | 32-voice VMEM (`A01–A32`) | 4,104 | `26e2b993018d73aed4024a2fd9d024f9a13c7d51a96f4f14fd236b83ba4b3fb4` |
| `tx81z_factory_bank_b.syx` | 32-voice VMEM (`B01–B32`) | 4,104 | `7ce3e8e2bea135e98db16a6fc207485aa30046fe919c822f3fbb303dc88a9e4f` |
| `tx81z_factory_bank_c.syx` | 32-voice VMEM (`C01–C32`) | 4,104 | `4a271c8a989a6817510aad49655b8e1a05aa1c0c701529a56082c39312310f4f` |
| `tx81z_factory_bank_d.syx` | 32-voice VMEM (`D01–D32`) | 4,104 | `f6f1ef230e474d3a42e43a47b3f98a7dc40d18b86173cfa34387b6a2d6c78167` |
| `tx81z_factory_perfs.syx` | 24-perf PMEM (`PF01–PF24`, padded to 32 slots per ROM `B1:$E2B8`) | 2,450 | `7a93cb8ecaf659bf45c5e8a1dad162fc4c9427601a42c4a6d9bcee1fde345f33` |

### Original 1983 DX7 ROM Cartridges — Clean-Room 4-Op Conversions
Converted offline using OpenAM-TX81Z's clean-room `Dx7ToTx81z` converter from the pre-split 4,096 B DX7 ROM1/ROM2 dumps (no GPL code). Because the DX7 is 6-operator sine-only with a Pitch EG and the TX81Z is 4-operator with 8 waveforms and no Pitch EG, these banks are native 4-op `YM2414` adaptations labeled `DX7 ROM* (4-OP)`.

| File | Source CRC32 | Bytes | SHA-256 |
| --- | --- | ---: | --- |
| `tx81z_dx7_rom1a_4op.syx` | `47802e18` (ROM1A) | 4,104 | `72ad3c9d0112a0a95018835fc6ca13a5ead04aa383632dc3b870208d25378115` |
| `tx81z_dx7_rom1b_4op.syx` | `de1c96ef` (ROM1B) | 4,104 | `c768907627c33cd09f794948c989a9d4a193e3c0d34ada8a159b5d7813413da1` |
| `tx81z_dx7_rom2a_4op.syx` | `b602324c` (ROM2A) | 4,104 | `f23cac8a664e581b5097affbe5001df078e1c9fde6acae566f9cd9e859404115` |
| `tx81z_dx7_rom2b_4op.syx` | `f5cc5253` (ROM2B) | 4,104 | `61564c2106eccace15da0761b2ba9f34ca540e0a4b45fc864bd0b2f424212f00` |
