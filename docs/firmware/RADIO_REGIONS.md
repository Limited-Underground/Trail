# MeshTrail radio regions

The MeshTrail app offers all twelve radio regions of the shared region catalog. The firmware keeps one row per region in [`region_radio_plan.hpp`](../../firmware/components/radio/include/opentrail/region_radio_plan.hpp): band, channels, the limits read from each regulator, and whether the board's radio covers the band. It is data and validation only. Checked 2026-12-01 (I-155).

**Only US915 transmits**, on the unchanged 925.1 MHz bench profile. Every other region stays silent until a technical radio review is approved. A compile-time check in the header stops any build that includes it if another row turns transmit on (today only the host test includes it; no board firmware uses the table yet). A host test keeps the table equal to the region catalog and to the bench target's US915-only transmit rule.

## Region table

Channels are the LoRa Alliance [RP002-1.0.5](https://resources.lora-alliance.org/document/rp002-1-0-5-lorawan-regional-parameters) default channels: an industry plan, not a regulator. e.r.p. is effective radiated power; EIRP is about 2.15 dB higher for the same figure.

| Region | Band and channels | Power and access limits | Official source | Heltec V4 (HTIT-WB32LAF) |
|---|---|---|---|---|
| US915 | 902–928 MHz. Bench: one 500 kHz channel at 925.1 MHz. Product route: 64 × 125 kHz hybrid from 902.3 MHz | Digital modulation: 1 W conducted, 8 dBm per 3 kHz, at least 500 kHz at 6 dB. Hopping: 0.4 s per channel. Antenna above 6 dBi reduces power | [47 CFR 15.247](https://www.ecfr.gov/current/title-47/chapter-I/subchapter-A/part-15/subpart-C/subject-group-ECFR2f2e5828339709e/section-15.247) (a), (b)(3), (b)(4), (e), (f) | Covered. **Transmits (bench profile)** |
| EU868 | 868.0–868.6 MHz; 868.1, 868.3, 868.5 MHz | 25 mW e.r.p.; 1 % duty cycle per hour, or LBT+AFA | [(EU) 2025/105](https://eur-lex.europa.eu/eli/dec_impl/2025/105/oj/eng) annex band 48; [ERC 70-03](https://docdb.cept.org/download/5013) annex 1 h1.5 | Covered. Silent |
| AU915 | 915–928 MHz; 64 × 125 kHz from 915.2 MHz | Frequency hopping: 1 W EIRP, at least 20 hopping frequencies. Any transmitter: 3 mW EIRP | [LIPD Class Licence 2025](https://www.legislation.gov.au/F2025L01047/asmade/text) sch. 1 table 8 item 1, cl. 39; table 1 item 20 | Covered. Silent |
| EU433 | 433.05–434.79 MHz; 433.175, 433.375, 433.575 MHz | 10 mW e.r.p.; 10 % duty cycle per hour | (EU) 2025/105 band 44b; ERC 70-03 g1 | **Not covered**: separate 433 MHz model. Silent |
| CN470 | 470–510 MHz; 470.9, 472.5, 474.1 MHz (first RP002 common join channels) | 50 mW e.r.p.; at most 1 s per transmission; LBT mandatory. **Civil metering only**: a messenger does not qualify | [MIIT 2019 No. 52](https://www.miit.gov.cn/jgsj/wgj/wjfb/art/2020/art_792ab84586c34b64bb391eb6496c0953.html) annex item 1(4) | **Not covered**: separate 470–510 MHz model. Silent |
| AS923-1 | 915–928 MHz; 923.2, 923.4 MHz; 400 ms dwell | Per country. Japan: 20 mW, LBT. Singapore: 100 mW e.r.p., 1 % | [ARIB STD-T108](https://www.arib.or.jp/english/html/overview/doc/5-STD-T108v1_4-E1.pdf) part 2 §3.2.1, §3.4; [IMDA TS SRD](https://www.imda.gov.sg/assets/21e568b7-62dc-4a0a-9e0c-efd232475bd8.pdf) table 1 row 30b | Covered. Silent |
| AS923-2 | 920–923 MHz; 921.4, 921.6 MHz | Per country (Indonesia, Vietnam): **unverified** | No official text found | Covered. Silent |
| AS923-3 | 915–921 MHz; 916.6, 916.8 MHz | Per country (Philippines and others): **unverified** | No official text found | Covered. Silent |
| AS923-4 | 917–920 MHz; 917.3, 917.5 MHz | Per country (Israel): **unverified** | No official text found | Covered. Silent |
| KR920 | 917–923.5 MHz; 922.1, 922.3, 922.5 MHz | 25 mW EIRP from 922.1 MHz; LBT (5 ms listen, below −65 dBm, 4 s max), hopping, or 1 % per 40 s | [MSIT notice 2026-70](https://www.law.go.kr/LSW/admRulInfoP.do?admRulSeq=2100000288352) art. 8(4) | Covered. Silent |
| IN865 | 865–868 MHz; 865.0625, 865.4025, 865.985 MHz | 25 mW e.r.p.; 1 % duty cycle (non-specific devices). Type approval required | G.S.R. 853(E) of 2021, table I, rule 5 ([Gazette copy](https://www.thc.nic.in/Central%20Governmental%20Rules/use%20of%20low%20power%20Equipment%20in%20the%20frequency%20band%20865%20to%20868%20MHz%20for%20Short%20Range%20Devices%20Exemption%20from%20Licence%20Rules,2021.pdf)) | Covered (see note 1). Silent |
| RU864 | 868.7–869.2 MHz; 868.9, 869.1 MHz | **Unverified**: this band's row could not be read unambiguously, and no current official text was found | SCRF decision 07-20-03-001 appendix 11 (unofficial reprint only) | Covered. Silent |

Heltec's [V4.2.0 datasheet](https://resource.heltec.cn/download/WiFi_LoRa_32_V4/datasheet/WiFi_LoRa_32_V4.2.0.pdf) lists four models. HTIT-WB32LAF, the bench boards' model, covers 863–928 MHz at 28 ± 1 dBm. Separate low-power models cover 433 MHz and 470–510 MHz. The [product page](https://heltec.org/project/wifi-lora-32-v4/) agrees ("High-power version: 863-928MHz"). The SX1262 radio chip itself covers 150–960 MHz, but the board's front end and antenna are band-specific.

1. Table 1.5 of the same datasheet gives the model as 868–928 MHz but names IN865 as compatible; table 3.5.1 gives 863–928 MHz. The firmware uses 863 MHz. A bench check settles it.
2. The board's front end (GC1109 on V4.2, KCT8103L on V4.3) has no maker datasheet that confirms its range; only a distributor summary gives 860–930 MHz for the GC1109.
3. The high-power model reaches 28 dBm, far above most limits here. Any enabled region needs a power cap set below its limit, allowing for antenna gain.

## Before any region other than US915 may transmit

The technical radio review (I-012) must confirm:

- the device category for a messenger where the reading is open (KR920 "USN", IN865 table I, AU915 hopping vs digital modulation) and for CN470 (metering only, so no use);
- the missing official limits: AS923-2, -3, -4 per country, and RU864;
- a duty-cycle or dwell ledger per region (EU868 1 % per hour, EU433 10 %, IN865 1 %, KR920 1 % per 40 s, AS923 400 ms), built on the existing US hopping ledger;
- LBT where required (KR920 option, Japan, CN470);
- the transmit power setpoint per region, with antenna gain and cable loss, and each board's type approval (IN865 requires it).

A bench (conducted, no antenna transmission, owner present) must confirm:

- the output power at each setpoint on the actual board revisions (V4.2 and V4.3);
- frequency accuracy and occupied bandwidth at the edge channels (EU868 868.5 MHz; IN865 865.0625 MHz sits exactly on the band edge, so it needs a frequency-error margin or a moved channel);
- that the high-power model works at 865 MHz (note 1).

## Other boards

The region rows hold no board data. A board adds its own `BoardBandCoverage` (model and stated band) and calls `region_transmit_decision`. The header uses only the C++17 standard library, so a PlatformIO target such as the Repeater can include it from `firmware/components/radio/include`.
