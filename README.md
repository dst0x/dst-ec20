# dst-ec20

Lightweight, portable C driver for the **Quectel EC20 / EC2x** LTE modem over AT commands.
No `malloc`, no OS dependency, no vendor HAL: you supply a UART and a millisecond tick.

AT syntax follows the *EC2x/EG9x/EG2x-GEM05 AT Commands Manual V2.0* and the LTE Standard
TCP/IP, HTTP(S), MQTT, FILE, SSL and GNSS application notes.

| Feature | File | AT commands |
|---|---|---|
| Core: parser, URC, execution | `src/ec20.c` | all |
| Power, info, SIM, network, PDP, NTP, SSL | `src/ec20_modem.c` | `CFUN` `CMEE` `GSN` `QCCID` `CSQ` `CPIN` `CREG/CGREG/CEREG` `COPS` `QICSGP` `QIACT` `QIDEACT` `QNTP` `CCLK` `QSSLCFG` |
| TCP/UDP sockets | `src/ec20_sock.c` | `QIOPEN` `QISEND` `QIRD` `QICLOSE` |
| HTTP(S) | `src/ec20_http.c` | `QHTTPCFG` `QHTTPURL` `QHTTPGET` `QHTTPPOST` `QHTTPREAD` |
| MQTT (modem built-in) | `src/ec20_mqtt.c` | `QMTCFG` `QMTOPEN` `QMTCONN` `QMTSUB` `QMTPUBEX` `QMTDISC` … |
| SMS | `src/ec20_sms.c` | `CMGF` `CNMI` `CMGS` `CMGR` `CMGD` |
| GNSS | `src/ec20_gnss.c` | `QGPS` `QGPSLOC` `QGPSEND` |
| File (UFS/RAM) | `src/ec20_file.c` | `QFLST` `QFDEL` `QFUPL` `QFOPEN` `QFREAD` |

Binary payloads (`+QIRD`, HTTP body, files, `+QMTRECV`) are read by length, so CRLF, quotes or
`OK` inside the data never break parsing. Modules can be disabled with `EC20_CFG_USE_*`.

## Porting to your MCU

The core only talks to hardware through `ec20_hal_t` (see `include/ec20.h`):

| Callback | Required | Notes |
|---|---|---|
| `send(ctx, data, len)` | yes | blocking UART TX, return bytes sent or `< 0` |
| `recv(ctx, buf, max)` | yes | **non-blocking**, drain from a DMA/ISR ring buffer, return count |
| `get_tick_ms(ctx)` | yes | monotonic milliseconds |
| `delay_ms`, `pwrkey`, `reset` | optional | power-on sequence and retries |
| `lock`, `unlock`, `idle` | optional | RTOS only: mutex and yield while waiting |

Steps: copy `ports/template/ec20_port_template.c`, fill the TODOs, call `ec20_init()`.
Call `ec20_process()` periodically (bare-metal main loop or a low-priority RTOS thread) so
URCs are handled.

Requirements on the UART: 115200 8N1 default, **no lost RX bytes** while your code is busy
(DMA circular or interrupt ring buffer), and RTS/CTS recommended for large HTTP/file transfers.

Included ports/examples:

| Path | Status |
|---|---|
| `ports/posix` + `examples/posix_mqtt` | builds in CI (Linux/macOS, EC20 over USB `/dev/ttyUSB2`) |
| `ports/template` | skeleton for any MCU |
| `examples/stm32_hal_bare_metal` | illustrative sketch (HAL + DMA circular RX), not built in CI |

The original target of this library is an STM32L4 board running ThreadX; that RTOS glue lives
in the application, not in this repository.

## Build and test (host)

```sh
cmake -S . -B build -DEC20_BUILD_POSIX=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

The unit tests drive the library against a simulated modem, no hardware needed.

Use in your project:

```cmake
add_subdirectory(ec20)
target_link_libraries(app PRIVATE dst::ec20)
```

Configuration: see `include/ec20_opts.h`; override with `-D` flags or a `ec20_opts_user.h`
(define `EC20_USE_USER_OPTS`).

## Limitations

- EC20/EC2x family only. Other Quectel modules (BG96, EC200) use different AT syntax.
- Blocking API; one command at a time per `ec20_t`.
- Verified on EC20CEFRGR06A04M4G firmware (network attach, NTP, MQTT, HTTP).

## License

MIT, see `LICENSE`.
