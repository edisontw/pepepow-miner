# Ampere GPU clock-profile candidates for future benchmarking

These settings were supplied by the Owner as a future benchmark suggestion, attributed to Foztor:

| Profile | Memory clock | Core clock |
| --- | ---: | --- |
| Efficiency candidate | 810 MHz | approximately 1845 MHz |
| Maximum-hash candidate | unchanged/at operator-selected setting | core unlocked |

These values are **not measured or independently verified** on this miner, a specific GPU, or a defined power limit. They are benchmark inputs only, not recommendations for an unattended miner. Desktop Alpha does not read or change GPU clock, power, fan, or voltage controls. No automatic clock control is planned in this change.

Any later benchmark should record exact GPU model and VBIOS, driver version, board/power limit, ambient and temperature conditions, power draw, run duration, stability, accepted-work behavior, and before/after settings. It must preserve CPU full-digest recheck and the existing strict FP64 build settings.
