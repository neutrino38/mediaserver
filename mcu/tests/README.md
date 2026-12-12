# Tests automatisés du mediaserver (mcu) — GoogleTest

Suite de tests unitaires et d'intégration pour le binaire **mcu**, bâtie sur
**GoogleTest**. Elle **remplace les harnais manuels historiques** `mcu/src/rtmptest.cpp`
et `mcu/src/wstest.cpp` par des tests autonomes, déterministes et assertifs.

📖 **Conception, organisation détaillée et défauts découverts : voir
[`TEST.md`](../../TEST.md) à la racine du dépôt.**

## Lancer les tests

Depuis le répertoire `mcu/` (là où `install.ksh` invoque `make`) :

```sh
make -j4 check         # compile puis exécute toute la suite, en parallèle
make check-serial      # la même suite, dans un seul processus
make -j4 tests         # compile seulement (produit tests/runtests)
./tests/runtests       # relancer sans recompiler
```

Chaque source de test a son objet, dans `media/build/debug/tests/`. Un fichier
de test modifié se recompile donc seul, en une dizaine de secondes, et `-j`
compile plusieurs fichiers à la fois.

`make check` répartit les suites entre plusieurs processus
(`tests/run_parallel.py`). Un lot dure la part d'un processus, ou le test le
plus long s'il dure plus. Il n'y a donc jamais plus de lots que de processus.
Une suite plus longue qu'un lot est coupée : ses tests partent dans des
processus différents. Exemple : avec 16 processus, `SpeechProcessorAsr`
(25 s) est coupée, `BfcpUdp` aussi.

Un test doit donc passer seul dans son processus :

- pas de port fixe. Un serveur de test prend son port avec
  `testnet::FreePort()` (`tests/freeport.h`). Ce port est tiré sous la plage
  éphémère du noyau (32768 et plus) : aucun `connect()` d'un autre processus ne
  peut le prendre avant que le serveur ne le lie ;
- pas de fichier au même nom qu'un autre test ;
- pas d'état laissé par un test précédent. Un objet commun créé au premier
  usage, comme `RtpSessionSet::Default()`, se crée avant la mesure qui
  l'ignorerait.

Pour le vérifier, lancer chaque test seul :

```sh
for t in $(./tests/runtests --gtest_list_tests | awk '/^[^ ]/{s=$1} /^  /{print s $1}'); do
	./tests/runtests --gtest_filter="$t" >/dev/null 2>&1 || echo "ECHEC $t"
done
```

- `CHECK_JOBS=<n>` fixe le nombre de processus simultanés. Par défaut : deux
  fois le nombre de cœurs, et au moins 4, car la suite attend plus qu'elle ne
  calcule.
- Les lots sont équilibrés sur les durées par test du passage précédent,
  gardées dans `media/build/debug/tests/run/timings.json`.
- Sur une machine à 2 cœurs, le CPU limite la suite : plus de 8 processus n'y
  gagne rien.
- Les journaux du mcu de chaque lot sont dans
  `media/build/debug/tests/run/batch-NNN.log`. La sortie complète d'un lot en
  échec est affichée à la fin.

Un test qui suppose une machine au repos (une durée murale, une attente
courte) échoue en parallèle. La borne d'un tel test se calcule sur le temps
mesuré, ou se place loin du défaut qu'il cherche.

Filtrer une suite ou un test précis :

```sh
./tests/runtests --gtest_filter='RtmpChunk.*'
./tests/runtests --gtest_filter='WebSocketEcho.HandshakeAndTextEcho'
```

Les `Log()`/`Error()`/`Debug()` du mcu ne sortent pas dans le terminal. Avec
`./tests/runtests` ou `make check-serial`, ils vont dans `tests/test.log`,
écrasé à chaque lancement. `GTEST_MCU_LOG` change
le chemin ; `GTEST_MCU_LOG=-` les remet sur stdout, mêlés au rapport gtest.

Tracer les `Debug()` du mcu pendant les tests (silencieux par défaut) :

```sh
GTEST_MCU_DEBUG=1 ./tests/runtests
```

### Prérequis

- **GoogleTest système** : `gtest` (`pkg-config gtest`). Sur AlmaLinux 9 :
  `dnf install gtest-devel`.
- La cible se lie contre **tous les objets du mcu** (`$(OBJS)` de `mcu/Makefile`),
  qui doivent avoir été bâtis au préalable : lancer d'abord `./install.ksh localcompile`.

> **Pas de `-lgtest_main`.** La suite fournit son **propre `main()`**
> (`test_env.cpp`), qui installe l'environnement global de la suite.
> Détails dans [`TEST.md`](../../TEST.md).

## Fichiers

| Fichier | Suite(s) | Remplace |
|---|---|---|
| `test_env.cpp` | `Smoke` | — |
| `test_amf.cpp` | `Amf` | rtmptest |
| `test_rtmp.cpp` | `RtmpChunk`, `RtmpAudio`, `RtmpVideo`, `RtmpMessage`, `RtmpMediaFrame`, `RtmpChunkInput` | **rtmptest** (et suite ADVERSE RTMP : message de longueur nulle, trame vide, flux sans message ouvert) |
| `test_websocket_frame.cpp` | `WebSocketFrame` | wstest |
| `test_websocket_echo.cpp` | `WebSocketEcho` | **wstest** |
| `test_rtp.cpp` | `Rtp`, `RtpRtcp`, `RtpAdversarial`, `RtpHeader` | — (round-trips RTP + capture `fixtures/rtp_rtcp.pcap` + suite ADVERSE de l'en-tête : CSRC et extension qui ne tiennent pas dans le datagramme) |
| `test_mosaic_composition.cpp` | `MosaicGeometry`, `MosaicComposition` | — (géométrie des 12 dispositions + composition avfilter vérifiée pixel à pixel) |
| `test_codec_type.cpp` | `CodecType` | — (le membre `type` d'un codec doit être lisible via un pointeur de base) |
| `test_rtp_latching.cpp` | `RtpLatching` | — (latching RTP symétrique : où le média atterrit réellement, via un socket sonde en loopback) |
| `test_rtp_stream_lock.cpp` | `RTPStreamLock` | — (le réacteur n'attend jamais un consommateur parqué : un renommage de SSRC aboutit en quelques ms, avec un puis deux consommateurs sur la même session) |
| `test_rtp_renegotiation.cpp` | `RtpRenegotiation` | — (le trou de l'offre/réponse : un payload type renuméroté par un re-INVITE est rattrapé, un codec retiré ne l'est pas) |
| `test_rtcp.cpp` | `Rtcp*` (7 suites) | — (suite ADVERSE RTCP : longueurs et compteurs menteurs, page de garde ; `IsRTCP` et garde compound) |
| `test_red_fec_hardening.cpp` | `RedPayload`, `FecData`, `FecDecoder` | — (suite ADVERSE RED/ULPFEC : blocs sans fin, longueurs de protection mensongères) |
| `test_websocket_http_hardening.cpp` | `WebSocketHandshake` | — (poignée de main envoyée octet par octet : URL et en-têtes doivent être réassemblés) |
| `test_ws_client_seams.cpp` | `WsClientSeams` | — (coutures du mode client WebSocket : code de statut, reliquat, sérialisation de la requête, transport prêt) |
| `test_ws_client_handshake.cpp` | `WsClientHandshake` | — (connexion WebSocket **sortante** : poignée de main contre le vrai serveur, trame collée au 101, échec avant le 101, masquage sur le fil) |
| `test_ws_client_connect.cpp` | `WsClientConnect` | — (`WebSocketServer::Connect` : une URL `ws://` devient une jambe ouverte, en v4 et en v6 entre crochets ; chemin et query sur le fil ; échec synchrone sans notification, port fermé notifié) |
| `test_ws_client_tls.cpp` | `WsClientTls` | — (jambe `wss://` **sortante** : ouverture et écho dans le tunnel, vérification du pair refusée sans son autorité et acceptée avec, sur une adresse littérale ; certificat et autorité jetables de `wstlsfixture.h`) |
| `test_ws_client_endpoint.cpp` | `WsClientEndpoint` | — (la jambe texte JSR-309 en mode **client** : pontage RTP ↔ WebSocket dans les deux sens, coupure annoncée par U+FFFD des deux côtés et texte de la coupure perdu, reprise indéfinie arrêtée par `End()`, URL inutilisable refusée tout de suite, cible publiée au lieu de l'écoute, ouverture muette abandonnée. **Deux tests durent 5 à 7 s** : ils attendent le backoff de reprise, qui est la chose à prouver) |
| `test_ws_client_xmlrpc.cpp` | `WsClientXmlRpc` | — (la jambe sortante vue du CONTRÔLEUR : `ConnectMediaConnection` recensée dans `jsr309CmdList`, ordre et typage des paramètres, jambe armée qui atteint le pair, média non texte et URL inutilisable refusés, identifiants inconnus, appel mal typé qui ne tue pas le serveur) |
| `test_remote_rate_estimator.cpp` | `RateControlEstimator`, `RateControlBrake` | — (machine AIMD : suivi du débit, plafond fenêtré, frein, listeners) |
| `test_overuse_detector.cpp` | `RateControlDetector`, `RateControlJitter` | — (détecteur par flux : table de scénarios par phases, invariants du filtre de Kalman) |
| `test_remb_throttler.cpp` | `RateControlThrottler`, `RateControlRemb` | — (amortisseur du feedback sortant : table de décision, trois scénarios ; paquet REMB). `make check-ratecontrol` joue les trois fichiers |

## `tools/` — ce qui n'est pas un test

`tools/` ne contient aucun test unitaire et n'est pas compilé (`$(TESTSRCS)` ne
ramasse que `tests/*.cpp`) : c'est l'outillage de la **séance de mesure** du lot 3
du contrôle de débit — injection `tc netem` et dépouillement des traces `BWE:`
d'un appel réel. Voir [`tools/README.md`](tools/README.md).
