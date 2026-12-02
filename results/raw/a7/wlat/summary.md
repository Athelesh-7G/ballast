# A7 Part 2: write() latency with measured fsync overlap (E-Q; informal platform facts, not claims)

Source: `results/raw/a7/full` (local full series, see manifest.csv) analysed by `scripts/wlat-classify.py`. Units: µs; percentiles nearest-rank.

## W-idle

| trial | valid | B writes | A fsyncs | overlapping | ovl n | ovl p50 | ovl p95 | ovl p99 | ovl max | ovl >1ms | ovl >5ms | ovl >10ms | non-ovl n | non p50 | non p95 | non p99 | non max | non >1ms | non >5ms | non >10ms | lateness p99 | lateness max |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| W-idle-t1 | yes | 30000 | 0 | N/A | N/A | - | - | - | - | - | - | - | 30000 | 15.3 | 40.6 | 61.5 | 52793.3 | 12 | 11 | 7 | 1161.5 | 51931.5 |
| W-idle-t2 | yes | 30000 | 0 | N/A | N/A | - | - | - | - | - | - | - | 30000 | 15.3 | 40.4 | 60.1 | 52266.2 | 8 | 7 | 4 | 1130.0 | 51173.8 |
| W-idle-t3 | yes | 30000 | 0 | N/A | N/A | - | - | - | - | - | - | - | 30000 | 15.2 | 40.3 | 54.0 | 53262.6 | 7 | 6 | 5 | 963.1 | 52010.6 |
| **pooled (3 valid)** | | 90000 | 0 | N/A | N/A | - | - | - | - | - | - | - | 90000 | 15.3 | 40.4 | 58.9 | 53262.6 | 27 | 24 | 16 | 1143.0 | 52010.6 |

Adequacy: 3 valid trials; pooled overlapping writes N/A (rule: 3 valid trials) -> **ADEQUATE**

Topology (requested: A and B runmask 0x4 FIFO 65/70, dirtier 0x8 FIFO 10, controller run+inh 0x4):

| trial | thread | initial (inherited) run/inh | set calls | established | final | host pidin start | host pidin end | timing |
|---|---|---|---|---|---|---|---|---|
| W-idle-t1 | A | NOT RUN | | | | | | |
| W-idle-t1 | B (tid 2) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 70 | fin 0x4 FIFO 70 | pidin-start 0x4 (70, 'f') | pidin-end 0x4 (70, 'f') | end_ts 2326039670451 |
| W-idle-t1 | dirtier | NOT RUN | | | | | | |
| W-idle-t1 | controller (tid 1) | init 0xf/0xf | set run+inh 0x4 rc 0 | est 0x4/0x4 policy 2 prio 10 | sem_wait rc 0, spurious 0 | pidin-start 0x4/0x4 (10, 'r') | pidin-end 0x4/0x4 (10, 'r') | wake 2326039675173 >= latest worker end 2326039670451 (+4722 ns) |
| W-idle-t2 | A | NOT RUN | | | | | | |
| W-idle-t2 | B (tid 2) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 70 | fin 0x4 FIFO 70 | pidin-start 0x4 (70, 'f') | pidin-end 0x4 (70, 'f') | end_ts 2389880778696 |
| W-idle-t2 | dirtier | NOT RUN | | | | | | |
| W-idle-t2 | controller (tid 1) | init 0xf/0xf | set run+inh 0x4 rc 0 | est 0x4/0x4 policy 2 prio 10 | sem_wait rc 0, spurious 0 | pidin-start 0x4/0x4 (10, 'r') | pidin-end 0x4/0x4 (10, 'r') | wake 2389880782050 >= latest worker end 2389880778696 (+3354 ns) |
| W-idle-t3 | A | NOT RUN | | | | | | |
| W-idle-t3 | B (tid 2) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 70 | fin 0x4 FIFO 70 | pidin-start 0x4 (70, 'f') | pidin-end 0x4 (70, 'f') | end_ts 2453687716956 |
| W-idle-t3 | dirtier | NOT RUN | | | | | | |
| W-idle-t3 | controller (tid 1) | init 0xf/0xf | set run+inh 0x4 rc 0 | est 0x4/0x4 policy 2 prio 10 | sem_wait rc 0, spurious 0 | pidin-start 0x4/0x4 (10, 'r') | pidin-end 0x4/0x4 (10, 'r') | wake 2453687720534 >= latest worker end 2453687716956 (+3578 ns) |

INVALID trials: none


## W-fsync

| trial | valid | B writes | A fsyncs | overlapping | ovl n | ovl p50 | ovl p95 | ovl p99 | ovl max | ovl >1ms | ovl >5ms | ovl >10ms | non-ovl n | non p50 | non p95 | non p99 | non max | non >1ms | non >5ms | non >10ms | lateness p99 | lateness max |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| W-fsync-t1 | yes | 30000 | 600 | 1990 | 1990 | 15.3 | 6663.9 | 7233.2 | 9532.6 | 600 | 564 | 0 | 28010 | 15.1 | 39.7 | 54.6 | 192.6 | 0 | 0 | 0 | 5031.2 | 8530.4 |
| W-fsync-t2 | yes | 30000 | 600 | 2097 | 2097 | 14.2 | 6628.5 | 7372.9 | 53946.9 | 600 | 581 | 2 | 27903 | 15.3 | 40.2 | 49.1 | 293.1 | 0 | 0 | 0 | 5108.7 | 52855.0 |
| W-fsync-t3 | yes | 30000 | 600 | 1965 | 1965 | 14.7 | 6752.3 | 7625.4 | 12331.6 | 600 | 586 | 1 | 28035 | 15.2 | 40.1 | 48.3 | 576.1 | 0 | 0 | 0 | 5112.7 | 11261.0 |
| **pooled (3 valid)** | | 90000 | 1800 | 6052 | 6052 | 14.9 | 6693.5 | 7412.6 | 53946.9 | 1800 | 1731 | 3 | 83948 | 15.2 | 40.0 | 50.1 | 576.1 | 0 | 0 | 0 | 5088.2 | 52855.0 |

Adequacy: 3 valid trials; pooled overlapping writes 6052 (rule: 3 valid trials and >= 300 overlapping) -> **ADEQUATE**

Topology (requested: A and B runmask 0x4 FIFO 65/70, dirtier 0x8 FIFO 10, controller run+inh 0x4):

| trial | thread | initial (inherited) run/inh | set calls | established | final | host pidin start | host pidin end | timing |
|---|---|---|---|---|---|---|---|---|
| W-fsync-t1 | A (tid 3) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 65 | fin 0x4 FIFO 65 | pidin-start 0x4 (65, 'f') | pidin-end 0x4 (65, 'f') | end_ts 2517531942137 |
| W-fsync-t1 | B (tid 2) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 70 | fin 0x4 FIFO 70 | pidin-start 0x4 (70, 'f') | pidin-end 0x4 (70, 'f') | end_ts 2517621738277 |
| W-fsync-t1 | dirtier | NOT RUN | | | | | | |
| W-fsync-t1 | controller (tid 1) | init 0xf/0xf | set run+inh 0x4 rc 0 | est 0x4/0x4 policy 2 prio 10 | sem_wait rc 0, spurious 0 | pidin-start 0x4/0x4 (10, 'r') | pidin-end 0x4/0x4 (10, 'r') | wake 2517621741241 >= latest worker end 2517621738277 (+2964 ns) |
| W-fsync-t2 | A (tid 3) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 65 | fin 0x4 FIFO 65 | pidin-start 0x4 (65, 'f') | pidin-end 0x4 (65, 'f') | end_ts 2581364779888 |
| W-fsync-t2 | B (tid 2) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 70 | fin 0x4 FIFO 70 | pidin-start 0x4 (70, 'f') | pidin-end 0x4 (70, 'f') | end_ts 2581455805131 |
| W-fsync-t2 | dirtier | NOT RUN | | | | | | |
| W-fsync-t2 | controller (tid 1) | init 0xf/0xf | set run+inh 0x4 rc 0 | est 0x4/0x4 policy 2 prio 10 | sem_wait rc 0, spurious 0 | pidin-start 0x4/0x4 (10, 'r') | pidin-end 0x4/0x4 (10, 'r') | wake 2581455854322 >= latest worker end 2581455805131 (+49191 ns) |
| W-fsync-t3 | A (tid 3) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 65 | fin 0x4 FIFO 65 | pidin-start 0x4 (65, 'f') | pidin-end 0x4 (65, 'f') | end_ts 2645194440225 |
| W-fsync-t3 | B (tid 2) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 70 | fin 0x4 FIFO 70 | pidin-start 0x4 (70, 'f') | pidin-end 0x4 (70, 'f') | end_ts 2645283765834 |
| W-fsync-t3 | dirtier | NOT RUN | | | | | | |
| W-fsync-t3 | controller (tid 1) | init 0xf/0xf | set run+inh 0x4 rc 0 | est 0x4/0x4 policy 2 prio 10 | sem_wait rc 0, spurious 0 | pidin-start 0x4/0x4 (10, 'r') | pidin-end 0x4/0x4 (10, 'r') | wake 2645283777956 >= latest worker end 2645283765834 (+12122 ns) |

INVALID trials: none


## W-fsync-dirty

| trial | valid | B writes | A fsyncs | overlapping | ovl n | ovl p50 | ovl p95 | ovl p99 | ovl max | ovl >1ms | ovl >5ms | ovl >10ms | non-ovl n | non p50 | non p95 | non p99 | non max | non >1ms | non >5ms | non >10ms | lateness p99 | lateness max |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| W-fsync-dirty-t1 | yes | 30000 | 600 | 1665 | 1665 | 16.0 | 6357.2 | 7025.9 | 9548.8 | 600 | 584 | 0 | 28335 | 15.6 | 42.6 | 113.4 | 271.8 | 0 | 0 | 0 | 4826.1 | 8518.6 |
| W-fsync-dirty-t2 | yes | 30000 | 600 | 1512 | 1512 | 14.5 | 6405.4 | 7080.7 | 12935.1 | 600 | 584 | 1 | 28488 | 15.0 | 39.1 | 111.3 | 389.9 | 0 | 0 | 0 | 4748.5 | 11818.1 |
| W-fsync-dirty-t3 | yes | 30000 | 600 | 1507 | 1507 | 14.6 | 6381.0 | 6856.6 | 11197.2 | 600 | 578 | 1 | 28493 | 14.9 | 39.4 | 113.9 | 257.2 | 0 | 0 | 0 | 4653.8 | 10113.7 |
| **pooled (3 valid)** | | 90000 | 1800 | 4684 | 4684 | 15.2 | 6376.8 | 7025.9 | 12935.1 | 1800 | 1746 | 2 | 85316 | 15.1 | 40.7 | 112.7 | 389.9 | 0 | 0 | 0 | 4753.9 | 11818.1 |

Adequacy: 3 valid trials; pooled overlapping writes 4684 (rule: 3 valid trials and >= 300 overlapping) -> **ADEQUATE**

Topology (requested: A and B runmask 0x4 FIFO 65/70, dirtier 0x8 FIFO 10, controller run+inh 0x4):

| trial | thread | initial (inherited) run/inh | set calls | established | final | host pidin start | host pidin end | timing |
|---|---|---|---|---|---|---|---|---|
| W-fsync-dirty-t1 | A (tid 3) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 65 | fin 0x4 FIFO 65 | pidin-start 0x4 (65, 'f') | pidin-end 0x4 (65, 'f') | end_ts 2709115681182 |
| W-fsync-dirty-t1 | B (tid 2) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 70 | fin 0x4 FIFO 70 | pidin-start 0x4 (70, 'f') | pidin-end 0x4 (70, 'f') | end_ts 2709205724147 |
| W-fsync-dirty-t1 | dirtier (tid 4) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x8 FIFO 10 | fin 0x8 FIFO 10 | pidin-start 0x8 (10, 'f') | pidin-end 0x8 (10, 'f') | end_ts 2709197826892 |
| W-fsync-dirty-t1 | controller (tid 1) | init 0xf/0xf | set run+inh 0x4 rc 0 | est 0x4/0x4 policy 2 prio 10 | sem_wait rc 0, spurious 0 | pidin-start 0x4/0x4 (10, 'r') | pidin-end 0x4/0x4 (10, 'r') | wake 2709205726716 >= latest worker end 2709205724147 (+2569 ns) |
| W-fsync-dirty-t2 | A (tid 3) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 65 | fin 0x4 FIFO 65 | pidin-start 0x4 (65, 'f') | pidin-end 0x4 (65, 'f') | end_ts 2772998401637 |
| W-fsync-dirty-t2 | B (tid 2) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 70 | fin 0x4 FIFO 70 | pidin-start 0x4 (70, 'f') | pidin-end 0x4 (70, 'f') | end_ts 2773088590549 |
| W-fsync-dirty-t2 | dirtier (tid 4) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x8 FIFO 10 | fin 0x8 FIFO 10 | pidin-start 0x8 (10, 'f') | pidin-end 0x8 (10, 'f') | end_ts 2773080665301 |
| W-fsync-dirty-t2 | controller (tid 1) | init 0xf/0xf | set run+inh 0x4 rc 0 | est 0x4/0x4 policy 2 prio 10 | sem_wait rc 0, spurious 0 | pidin-start 0x4/0x4 (10, 'r') | pidin-end 0x4/0x4 (10, 'r') | wake 2773088593422 >= latest worker end 2773088590549 (+2873 ns) |
| W-fsync-dirty-t3 | A (tid 3) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 65 | fin 0x4 FIFO 65 | pidin-start 0x4 (65, 'f') | pidin-end 0x4 (65, 'f') | end_ts 2836861553774 |
| W-fsync-dirty-t3 | B (tid 2) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 70 | fin 0x4 FIFO 70 | pidin-start 0x4 (70, 'f') | pidin-end 0x4 (70, 'f') | end_ts 2836951709582 |
| W-fsync-dirty-t3 | dirtier (tid 4) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x8 FIFO 10 | fin 0x8 FIFO 10 | pidin-start 0x8 (10, 'f') | pidin-end 0x8 (10, 'f') | end_ts 2836943711056 |
| W-fsync-dirty-t3 | controller (tid 1) | init 0xf/0xf | set run+inh 0x4 rc 0 | est 0x4/0x4 policy 2 prio 10 | sem_wait rc 0, spurious 0 | pidin-start 0x4/0x4 (10, 'r') | pidin-end 0x4/0x4 (10, 'r') | wake 2836951712633 >= latest worker end 2836951709582 (+3051 ns) |

INVALID trials: none


## W-shm

| trial | valid | B writes | A fsyncs | overlapping | ovl n | ovl p50 | ovl p95 | ovl p99 | ovl max | ovl >1ms | ovl >5ms | ovl >10ms | non-ovl n | non p50 | non p95 | non p99 | non max | non >1ms | non >5ms | non >10ms | lateness p99 | lateness max |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| W-shm-t1 | yes | 30000 | 600 | 2000 | 2000 | 11.9 | 19.9 | 52.1 | 177.9 | 0 | 0 | 0 | 28000 | 11.8 | 25.1 | 59.3 | 330.9 | 0 | 0 | 0 | 1181.5 | 3923.4 |
| W-shm-t2 | yes | 30000 | 600 | 2023 | 2023 | 11.7 | 16.6 | 31.7 | 115.0 | 0 | 0 | 0 | 27977 | 11.7 | 24.4 | 26.7 | 151.7 | 0 | 0 | 0 | 1124.5 | 2345.8 |
| W-shm-t3 | yes | 30000 | 600 | 2002 | 2002 | 11.8 | 17.2 | 29.4 | 49.9 | 0 | 0 | 0 | 27998 | 11.7 | 24.2 | 26.3 | 108.6 | 0 | 0 | 0 | 1130.7 | 3737.2 |
| **pooled (3 valid)** | | 90000 | 1800 | 6025 | 6025 | 11.8 | 17.9 | 35.8 | 177.9 | 0 | 0 | 0 | 83975 | 11.7 | 24.6 | 29.7 | 330.9 | 0 | 0 | 0 | 1164.2 | 3923.4 |

Adequacy: 3 valid trials; pooled overlapping writes 6025 (rule: 3 valid trials and >= 300 overlapping) -> **ADEQUATE**

Topology (requested: A and B runmask 0x4 FIFO 65/70, dirtier 0x8 FIFO 10, controller run+inh 0x4):

| trial | thread | initial (inherited) run/inh | set calls | established | final | host pidin start | host pidin end | timing |
|---|---|---|---|---|---|---|---|---|
| W-shm-t1 | A (tid 3) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 65 | fin 0x4 FIFO 65 | pidin-start 0x4 (65, 'f') | pidin-end 0x4 (65, 'f') | end_ts 2900848601761 |
| W-shm-t1 | B (tid 2) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 70 | fin 0x4 FIFO 70 | pidin-start 0x4 (70, 'f') | pidin-end 0x4 (70, 'f') | end_ts 2900939642967 |
| W-shm-t1 | dirtier | NOT RUN | | | | | | |
| W-shm-t1 | controller (tid 1) | init 0xf/0xf | set run+inh 0x4 rc 0 | est 0x4/0x4 policy 2 prio 10 | sem_wait rc 0, spurious 0 | pidin-start 0x4/0x4 (10, 'r') | pidin-end 0x4/0x4 (10, 'r') | wake 2900939646781 >= latest worker end 2900939642967 (+3814 ns) |
| W-shm-t2 | A (tid 3) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 65 | fin 0x4 FIFO 65 | pidin-start 0x4 (65, 'f') | pidin-end 0x4 (65, 'f') | end_ts 2964692719027 |
| W-shm-t2 | B (tid 2) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 70 | fin 0x4 FIFO 70 | pidin-start 0x4 (70, 'f') | pidin-end 0x4 (70, 'f') | end_ts 2964782674470 |
| W-shm-t2 | dirtier | NOT RUN | | | | | | |
| W-shm-t2 | controller (tid 1) | init 0xf/0xf | set run+inh 0x4 rc 0 | est 0x4/0x4 policy 2 prio 10 | sem_wait rc 0, spurious 0 | pidin-start 0x4/0x4 (10, 'r') | pidin-end 0x4/0x4 (10, 'r') | wake 2964782677375 >= latest worker end 2964782674470 (+2905 ns) |
| W-shm-t3 | A (tid 3) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 65 | fin 0x4 FIFO 65 | pidin-start 0x4 (65, 'f') | pidin-end 0x4 (65, 'f') | end_ts 3028529959637 |
| W-shm-t3 | B (tid 2) | init 0x4/0x4 | setrm rc 0, SchedSet rc 0 errno 0 | est 0x4 FIFO 70 | fin 0x4 FIFO 70 | pidin-start 0x4 (70, 'f') | pidin-end 0x4 (70, 'f') | end_ts 3028620490668 |
| W-shm-t3 | dirtier | NOT RUN | | | | | | |
| W-shm-t3 | controller (tid 1) | init 0xf/0xf | set run+inh 0x4 rc 0 | est 0x4/0x4 policy 2 prio 10 | sem_wait rc 0, spurious 0 | pidin-start 0x4/0x4 (10, 'r') | pidin-end 0x4/0x4 (10, 'r') | wake 3028620493562 >= latest worker end 3028620490668 (+2894 ns) |

INVALID trials: none


A6 reference (E-Q, `results/raw/a6`): the plain write() before each fsync had pooled p50 62 µs (idle) and 41 µs (background writer).
