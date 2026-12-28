# Medooze media server fork

This software is a fork of the Medooze media server originally written by Sergio Murillo Garcia (itself derived from the Medooze / Fontventa projects). It is a multipoint conferencing unit (MCU) / media server maintained by IVèS that mixes and bridges audio, video, text and document-sharing media between Asterisk and SIP/WebRTC endpoints. It has been used as

- MCU
- Mediagateway / webrtc gateway.
- Media server

and can be used to provide these functions. It is controlled remotely over XML-RPC and also speaks RTMP, WebSocket, RTP/SRTP, BFCP and (optionally) RabbitMQ. It supports:

- Bitstream : RTP, SRTP, SRTP-DTLS (Webrtc); NACK, REMB, TMMBR, Text over Websocket, `transport_cc`
- RTMP (flash related protocol) support
- Audio Codecs : GSM, G.711, G.722, OPUS, AAC some others
- Video Codecs : H.263, H.263+, H.264, VP8, AV1
- Realtime text as RFC 4103 with RED support
- BFCP floor control for document / screen sharing

Main functions:

- Media playing and recording using local MP4 files.
- Audiomixer, videomixer, textmixer
- Video layout composition through mosaics, sidebars and picture-in-picture
- Logo and overlay


## XML-RPC interfaces

The mediaserver exposes two maintained XML-RPC interfaces

- a general purpose JSR309 interface that let an external controller connect and activate all mediaserver resources. It is documented in [JSR-309-API.md](docs/JSR-309-API.md).

- a specialized MCU API, oriented around conferences, participants and video mosaics. It is documented in [MCU-API.md](docs/MCU-API.md).

- other APIs are present but unmaintained.

## Documentation

| Document | Content |
|---|---|
| [NETWORK-CONFIGURATION.md](docs/NETWORK-CONFIGURATION.md) | **Network configuration, by use case**: public IP carried by the host, public IP behind a 1:1 NAT, two addresses (public + internal). Ports to open, verification, diagnosis. Read it before any deployment. |
| [MCU-API.md](docs/MCU-API.md) | MCU XML-RPC API (conferences, participants, mosaics) |
| [JSR-309-API.md](docs/JSR-309-API.md) | JSR-309 XML-RPC API |
| [RATE-CONTROL.md](docs/RATE-CONTROL.md) | Rate control: estimation, RTCP feedback, smoothing, key frames |
| [CODECS.md](docs/CODECS.md) | Codecs and negotiated `fmtp` parameters |
| [TEST.md](TEST.md) | Unit testing `mcu` |


## Building

The codebase is mostly C++ (in `mcu/`). Most of the codec / media plumbing now lives in the **libmedkit** framework. It
contains what used to be the base classes of the mediaserver and has been turned into some kind of C++ FFMPEG based media
framework. It is managed as a submodule. Voice activity detection comes from the **libvad** submodule (libfvad).

This version is intended to run on RHEL 9 / AlmaLinux 9 servers and runs on Debian / Ubuntu.

All build steps are driven by the `install.ksh` script at the root of the project. It takes a single argument selecting the action to perform. It detects the distribution family (`rpm` or `dpkg`) and picks the package names itself.

### 1. Install the build prerequisites


The build links dynamically against system packages. Install them once with:

```sh
./install.ksh prereq
```

### 2. Full local build

```sh
./install.ksh localcompile
```

This one-shot command:

1. checks that the required `-devel` packages are installed;
2. builds the only remaining source-only dependency into `./staticdeps`
   (`libmp4v2`);
3. initialises the git submodules if needed (`libmedikit` = codecs,
   `libvad` = voice activity detection) and
   builds their archives in-tree;
4. builds the `mcu` binary and the `speech-server` binary.

The resulting binaries are `bin/debug/mcu` and `bin/debug/speech-server`.

### speech-server

`speech-server` is a separate binary: speech recognition, speech synthesis,
text correction and text prediction, computed online by Mistral AI. It needs two more
development packages, installed by `./install.ksh prereq`: libcurl and the
nlohmann JSON headers (`json-devel` from EPEL, `nlohmann-json3-dev` on
Debian). To rebuild it alone:

```sh
make -C mcu speech-server
```

Its tests belong to the mcu suite (`make -C mcu check`). The mediaserver
itself is a client of speech-server (`[speech]` in its configuration file):
it links libcurl too, for its token requests. The correction
prompt is also checked against the real Mistral, by hand, with a key:

```sh
MISTRAL_API_KEY_FILE=~/.config/mistral/api.key make -C mcu check-speech-comp
```

The prediction prompt has the same kind of check, on the dialogs of
`mcu/tests/fixtures/speech/pred/dialogs.json`:

```sh
MISTRAL_API_KEY_FILE=~/.config/mistral/api.key make -C mcu check-speech-pred
```

Installation, configuration and API: `docs/SPEECH-SERVER.md`.

### Incremental rebuild

Once the dependencies and submodule archives already exist, you can rebuild
just the C++ binary with:

```sh
make -C mcu mcu
```

### Building the submodules individually

If you only need to (re)build one of the in-tree submodules:

```sh
./install.ksh libmedkit   # builds libmedkit.a (codecs)
./install.ksh libvad      # builds libfvad.a (voice activity detection)
```

### Cleaning

```sh
./install.ksh clean
```

This removes the RPM build tree and the previously generated packages, and
runs `make clean` for the `mcu` binary **and for both submodules**
(`libmedikit` and `libvad`) — objects, static archives and shared
objects — so the tree is left in a pristine state.


### Building the Debian package

```sh
./install.ksh localcompile      # the package ships bin/debug/mcu
./install.ksh deb               # -> mcumediaserver_<version>-<release>_<arch>.deb
                                #    and mediaserver-speech_<version>-<release>_<arch>.deb
```

It installs the same files as the RPM, with one Debian convention: the unit
goes to `/lib/systemd/system`. The `Depends:` field is **computed from the
binary itself** (its `DT_NEEDED` entries mapped to packages), so it follows the
ffmpeg version you built against instead of a hand-written list going stale.

The package is unsigned, and no APT repository publishes it: install it with
`sudo apt install ./mcumediaserver_<version>-<release>_<arch>.deb`.

## Building the RPM package

To produce the RPM packages (this is what the release build runs):

```sh
./install.ksh rpm nosign
```

It produces two packages: `mcumediaserver` and `mediaserver-speech`. The
second one does not depend on the first: it installs alone on a dedicated
machine.

## Running

The RPM installs the server as a **systemd service** (`mediaserver.service`,
replacing the old SysV `/etc/init.d/mediaserver` script). The binary is
`/opt/ives/bin/mediaserver`, the configuration lives in `/etc/mediaserver/`.

```sh
systemctl start mediaserver          # start
systemctl stop mediaserver           # stop (SIGTERM → clean shutdown)
systemctl restart mediaserver        # restart
systemctl status mediaserver         # status
systemctl enable  mediaserver        # start at boot
```

The unit runs the binary **in the foreground** (`Type=simple`) — it does *not*
use the `-f` daemon mode: systemd manages the process lifecycle and PID itself,
and a clean stop is done by sending `SIGTERM` (handled by `signing_handler`,
which flushes the event queues and stops the XML-RPC server). A crash triggers
an automatic restart (`Restart=on-failure`).

### Logs

Standard output/error are captured by systemd. The historical convention is
kept: they are appended to `/var/log/mcu.log`, and they are also available
through the journal:

```sh
tail -f /var/log/mcu.log             # historical convention
journalctl -u mediaserver -f         # through the systemd journal
```

The package ships `/etc/logrotate.d/mediaserver`: daily rotation, 14 days
kept, compressed, plus an early rotation past 500 MB (`copytruncate`,
since systemd keeps the file open). It is a configuration file, kept on
upgrade.

### Configuration

Every setting lives in one TOML file, `/etc/mediaserver/mediaserver.toml`.
The command line carries no setting at all:

```
mediaserver [--config <file>] [--check] [--hwprobe] [-h|--help]
```

| Argument | Description |
|---|---|
| `--config file` | Configuration file. Default: `/etc/mediaserver/mediaserver.toml`. |
| `--check` | Validates the file, then exits: `0` when it is valid. |
| `--hwprobe` | Tests each GPU capability, prints one line per verdict, then exits. It does not read the file: the server runs itself this way at startup. |
| `-h`, `--help` | Prints the version and the help, then exits. |

Any other argument stops the server with exit code `64`.

The package ships the file with **every key**, commented, with its default
value. To change a setting, uncomment the key and change its value. The rules:

- a missing key takes its default, so an empty file is valid;
- an unknown key or section is an error, like a wrong type or a value out of
  bounds;
- a missing, unreadable or invalid file stops the server with exit code `78`
  (`EX_CONFIG`). The unit does not restart it (`RestartPreventExitStatus=78`).
  The message names the file, the line and the column:

  ```
  -MCU cannot start: /etc/mediaserver/mediaserver.toml:14:1: unknown key 'websocket.porte'
  ```

Check the file, then restart the server: it never reloads its configuration.

```sh
/opt/ives/bin/mediaserver --config /etc/mediaserver/mediaserver.toml --check
systemctl restart mediaserver
```

> ⚠️ Behind a NAT, `public_ip` in `[network]` is **mandatory** — without it the
> SDP announces the private address and no media flows. See
> [NETWORK-CONFIGURATION.md](docs/NETWORK-CONFIGURATION.md).

### General settings

| Key | Default | Description |
|---|---|---|
| `[log] debug` | `false` | Enables debug logs. `POST /status/loglevel` changes it at run time ([loglevel-http.md](docs/reference/loglevel-http.md)). |
| `[control] port` | `8080` | Port of the HTTP server carrying the XML-RPC control API, the HTTP event streams and `/status/general`. |
| `[control] max_connections` | `15` | Simultaneous connections on that port, 2 to 4096. Each event queue being read holds one permanently; further clients wait. Lowered, with an error in the log, to what half of the open files limit can carry (3 files per connection: 170 for 1024). |
| `[rtmp] port` | `1935` | Port of the RTMP server. |
| `[tls] cert` | `/etc/mediaserver/mcu.crt` | PEM certificate of the server: DTLS, and `wss://` by default. |
| `[tls] key` | `/etc/mediaserver/mcu.key` | Its private key. |
| `[websocket] port` | `9090` | Port of the WebSocket server. |
| `[websocket] host` | `""` | Host name announced in the WebSocket endpoint URLs. Empty: the announced address. |
| `[websocket] secure` | `false` | `wss://` instead of `ws://`. It is the only key that turns `wss://` on. |
| `[websocket] cert`, `key` | `[tls]` values | Certificate and key of `wss://`. |
| `[websocket.client] verify` | `true` | Verify the certificate of a `wss://` server the mediaserver connects to (outgoing text legs). `false` for tests only. |
| `[websocket.client] ca` | `""` | Extra certificate authority (PEM), on top of the system store. |
| `[rtp] min_port` | `49152` | Lower bound of the RTP/RTCP port range. At least 1024. |
| `[rtp] max_port` | `65535` | Upper bound. At least `min_port` + 50. |

### Network

| Key | Default | Description |
|---|---|---|
| `public_ip` | `[]` (auto-detected) | Address of the **outside**, announced in the SDP. IPv4 **or IPv6**, at most one per family. **Mandatory behind a NAT.** |
| `nat` | `""` | Public address seen from the outside, when `public_ip` carries the **local** address of a NATed host (IPv4 only). `"auto"` discovers it through STUN. |
| `stun_server` | `"stun.l.google.com:19302"` | Server queried by `nat = "auto"`. |
| `internal_ip` | `[]` | Address of the **inside** (service network, SBC mode), at most one per family. **Restricts the control API to this address.** |
| `public_if` | `""` | Interface of the **outside**: its address is read at startup. `public_ip` wins, family by family. |
| `public_family` | `"v4"` | Families read on `public_if`: `"v4"`, `"v6"` or `"both"`. |
| `internal_if` | `""` | Interface of the **inside**. `internal_ip` wins, family by family. **Restricts the control API to the address read.** |
| `internal_family` | `"v4"` | Families read on `internal_if`. |
| `default_profile` | `"publicv4"` | Profile used by a call that requests none: `publicv4`, `publicv6`, `internalv4`, `internalv6`. |

> 📖 **These keys of `[network]` are configured together, and the details
> are in a dedicated document: [NETWORK-CONFIGURATION.md](docs/NETWORK-CONFIGURATION.md).**
> It goes by use case — public address carried by the host, public address
> behind a 1:1 NAT, two addresses (public + internal) — and gives the ports to
> open, the check at startup and the diagnosis of media failures.

### Addressing: the principle in ten lines

A media server handles **two addresses**: the one it **binds** (carried by a
network card of the machine, it decides the sending interface) and the one it
**announces** in the SDP (the one the peer will use to send it media). They are
identical on a directly exposed machine, and **different behind a NAT** —
mixing them up is the most frequent configuration failure: the call is set up,
no media flows.

The server therefore describes its addressing as **profiles** — `publicv4`,
`publicv6`, `internalv4`, `internalv6` —, each carrying this pair of addresses.
Most deployments use only one (`publicv4`). The startup logs the table, the
first place to look at when a call has no media:

```
-Profils d'adressage :
publicv4 : bind 192.168.1.10, annoncee 203.0.113.12 (NAT) [defaut]
publicv6 : indisponible
internalv4 : bind 172.16.0.5
internalv6 : indisponible
```

> 📖 **Everything else — the three use cases (public IP carried by the host,
> public IP behind a 1:1 NAT, two addresses public + internal), the ports to
> open, the verification, the diagnosis of media failures and the list of
> blocking checks at startup — is in
> [NETWORK-CONFIGURATION.md](docs/NETWORK-CONFIGURATION.md).**
>
> On the controller side, the `profile` parameter of `StartSending`/`StartReceiving`
> is described in `MCU-API.md` §6.7 bis and `JSR-309-API.md` §6.7 bis.

### Media

| Key | Default | Description |
|---|---|---|
| `[media] vad_period_ms` | `5000` | Period (in milliseconds) of the mosaic changes driven by voice activity detection (VAD). |
| `[media] hwaccel` | `true` | VAAPI acceleration: video decoding, encoding and mosaic composition on the GPU, with a per-case fallback to the CPU. `false`: the device is not even opened; use it when the VAAPI driver misbehaves. |
| `[media] hwprobe_timeout_secs` | `10` | Seconds granted at startup to the GPU probe. |
| `[speech] url`, `streaming_url`, `account` | `""` | The speech-server client: see `docs/SPEECH-SERVER.md`. |

### Event queues — expiry of abandoned sessions and conferences

| Key | Default | Description |
|---|---|---|
| `[events] queue_expires_secs` | `60` | Grace period, in seconds, without any long-poll client on an event queue, before the queue **and the objects that depend on it** are destroyed. `0` disables the cleanup (historical behaviour). Applies to **both control APIs**: the `MediaSession`s of `/jsr309` and the **conferences** of `/mcu`, each bound to a queue by its `queueId`. |

The controller's long-poll on `/events/jsr309/<queueId>` (or
`/events/mcu/<queueId>`) acts as a **proof of life**: it is re-established in
less than a second after a disconnection and the server sends a keep-alive on it
every 30 s. Sixty seconds without a reader therefore means a dead controller —
and without this cleanup its sessions and conferences (endpoints, mixers,
encoding threads, RTP ports) lived until the server restarted.

Two signals, a single delay:

1. **queue still there, but no longer read** → the attached objects are
   destroyed, then the queue;
2. **queue explicitly destroyed** (`EventQueueDelete`) while objects still
   reference it → the delay is **armed**, not executed: the objects only go
   away when it expires, which gives the controller a chance to come back.


### WebRTC — secure WebSocket (wss://)

The WebSocket transport (used in particular for real-time text and the
signalling channel of Web endpoints) can be served over TLS (`wss://`).

Its keys are in `[websocket]` and `[websocket.client]` (see *General
settings*). `secure = true` alone turns `wss://` on: giving a certificate does
not. Certificate and key default to those of `[tls]`.


### WebRTC — DTLS-SRTP certificate

WebRTC media (audio/video/text) is encrypted by **DTLS-SRTP**. The certificate
and the key used for the DTLS handshake are `cert` and `key` in `[tls]`,
`/etc/mediaserver/mcu.crt` and `/etc/mediaserver/mcu.key` by default.

This certificate is also the default for the secure WebSocket (see above). The
RPM generates it automatically if it is missing, through the `%post` script
`certcommunication.sh`: a self-signed **ECDSA P-256** certificate (SHA-256
signed, valid for 10 years), compatible with OpenSSL 3 and WebRTC browsers (the
historical RSA 1024 one was rejected).

# Modernization

## This mediaserver has been updated and modernized using Claude Code

- base media functions have been gathered into a framework called libmedkit to be able to reuse them in other telco servers
- ffmpeg is now used whenever it is possible and I intend to use more of it to take advantage of hardware acceleration
- use of C++17 and progressive replacement of older style C++ with std:: stuff.
- removal of some external media processing libraries in favor of ffmpeg and libfvad
