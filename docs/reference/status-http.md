# `/status/general` — ce que le serveur sait de lui-même

Ce point HTTP décrit le mediaserver : sa version, ses capacités réelles, son
chiffrement, son adressage et sa charge.

Il existe pour une raison précise. Un contrôleur qui ne peut pas **demander** ce
que le serveur sait faire finit par le **déclarer** de son côté. Cette copie
dérive. C'est arrivé : elixip offrait H.264 et VP8 alors que le serveur portait
AV1 depuis des mois, et un appel AV1 ↔ AV1 est mort en 488 avec un audio parfait
des deux côtés.

## 1. Interroger

```sh
# JSON — pour un contrôleur ou un script
curl http://mediaserver:8080/status/general

# Texte aligné — pour un humain
curl 'http://mediaserver:8080/status/general?format=text'
```

Deux rendus, **un seul état**. Le serveur collecte les faits une fois, puis les
rend deux fois. Les deux vues ne peuvent donc pas se contredire.

Comment le format est choisi :

| Requête | Rendu |
|---|---|
| `?format=text` | texte |
| `?format=json` | JSON |
| `Accept:` cite `text/html` ou `text/plain`, sans `application/json` | texte |
| tout le reste (`curl` par défaut, `Accept: */*`, aucun en-tête) | JSON |

Un navigateur reçoit donc la version lisible. Un contrôleur reçoit du JSON.

Le point ne demande **aucune authentification**, comme les autres `/status/*`.
Le réserver au réseau d'administration.

## 2. La réponse JSON

```json
{
  "server": {
    "product": "mediaserver",
    "version": "1.14.0",
    "buildDate": "2026-08-22 22:00:00 +0200",
    "hostname": "mcu-01.example.net",
    "pid": 4711,
    "startedAt": "2026-08-27T20:13:37Z",
    "uptimeSecs": 274353,
    "ffmpeg": "5.1.10"
  },
  "capabilities": {
    "audio": { "decode": ["OPUS","PCMU","..."], "encode": ["OPUS","PCMU","..."] },
    "video": { "decode": ["H264","VP8","AV1","VP6"], "encode": ["H264","VP8","AV1"] },
    "text":  { "rfc4103": true, "rfc4103Redundancy": true,
               "rfc8865": true, "websocket": true },
    "hardware": { "vaapi": true,
                  "videoEncoders": 3, "videoEncodersHw": 3,
                  "videoDecoders": 3, "videoDecodersHw": 3,
                  "hwFallbacks": 0 },
    "bfcp": true
  },
  "security": {
    "modes": ["none","sdes-srtp","dtls-srtp"],
    "sdesSuites": ["AES_CM_128_HMAC_SHA1_80","..."],
    "dtls": { "available": true,
              "srtpSuite": "AES_CM_128_HMAC_SHA1_80",
              "fingerprintSha256": "03:E9:..." }
  },
  "network": {
    "defaultProfile": "publicv4",
    "profiles": [
      { "name": "publicv4", "available": true, "default": true,
        "bindAddress": "172.21.105.71", "announcedAddress": "203.0.113.9",
        "source": "interface", "interface": "eth0" }
    ],
    "rtpPortRange": { "min": 49152, "max": 65535 },
    "websocketUrl": "ws://203.0.113.9:19090",
    "moteli": false,
    "eventQueueExpiresSecs": 60,
    "publicConnectivity": {
      "enabled": true, "intervalSecs": 60,
      "stunServer": "stun.l.google.com:19302",
      "ok": true,
      "probes": [
        { "profile": "publicv4", "state": "ok", "reason": null,
          "checkedAt": "2026-12-04T20:31:02Z",
          "stunServer": "74.125.250.129:19302",
          "announcedAddress": "203.0.113.9",
          "localPort": 50122,
          "mappedAddress": "203.0.113.9", "mappedPort": 50122 }
      ]
    }
  },
  "load": { "conferences": 1, "participants": 3, "mediaSessions": 2 },
  "speech": {
    "configured": true,
    "available": true, "unavailableReason": null,
    "checkedAt": "2026-10-19T08:14:05Z",
    "controlUrl": "http://speech.example.net:9200",
    "streamingUrl": "wss://speech.example.net:9201",
    "account": "clinique-nord",
    "streams": { "asr": 2, "tts": 1 },
    "reopenings": 1, "rotations": 4, "failures": 3,
    "lastFailure": { "at": "2026-10-19T08:12:40Z", "function": "asr",
                     "reason": "backend closed" }
  }
}
```

## 3. Les champs qui demandent une explication

### 3.1 `decode` et `encode` ne sont pas la même liste

C'est le point le plus important de cette réponse.

`decode` = ce que le serveur sait **recevoir**. `encode` = ce qu'il sait
**émettre**. Les deux ne coïncident pas : ffmpeg décode des codecs qu'il
n'encode pas. **VP6** est le cas d'école — il arrive dans les flux RTMP
entrants, et aucun encodeur VP6 n'existe.

Un contrôleur doit donc lire :

- `decode` pour construire ce qu'il **offre** en réception ;
- `encode` pour savoir ce qu'il peut **demander** au serveur de produire.

Confondre les deux, c'est demander au serveur d'émettre un codec qu'il ne sait
que recevoir.

Les listes viennent des fabriques de libmedikit
(`AudioCodecFactory`/`VideoCodecFactory`), seule autorité sur ce que la
bibliothèque compilée sait vraiment faire. Elles sont **ordonnées par
préférence**. Elles ne sont écrites à la main nulle part.

> À ne pas confondre avec la méthode XML-RPC `GetSupportedCodecs` de l'API
> `/mcu`, qui est un tableau figé de 8 codecs audio écrit à la main, sans OPUS,
> et qui répond *media not supported* pour la vidéo. `/status/general` est la
> réponse juste.

### 3.2 Les transports du texte temps réel

| Champ | Transport | Disponibilité |
|---|---|---|
| `rfc4103` | T.140 sur RTP | toujours (codec natif) |
| `rfc4103Redundancy` | redondance RED du RFC 4103 | toujours |
| `rfc8865` | T.140 sur data channel WebRTC | **suit `security.dtls.available`** |
| `websocket` | texte sur WebSocket | toujours |

`rfc8865` dépend du DTLS parce que le canal **est** du SCTP transporté dans des
records DTLS. Sans certificat lisible, il n'y a pas de data channel. La
dépendance est structurelle, pas une option de configuration.

### 3.3 Le chiffrement dépend du certificat

`modes` contient toujours `none` (une patte en clair reste acceptée) et
`sdes-srtp` (les clés arrivent par le SDP). `dtls-srtp` n'apparaît **que si le
certificat et la clé ont été lus au démarrage** (`/etc/mediaserver/mcu.crt` et
`mcu.key` par défaut).

`sdesSuites` liste les quatre suites que `SetLocalCryptoSDES` accepte
réellement. `dtls.srtpSuite` n'en donne qu'une : le DTLS annonce du GCM dans son
extension `use_srtp`, mais l'export de clés est fixé à la longueur
`AES_CM_128` — c'est bien la seule suite qu'une patte DTLS obtient.

### 3.4 Les profils d'adressage

Les quatre profils sont **toujours listés**, disponibles ou non. Un profil
absent de la réponse serait indiscernable d'un profil que le serveur ignore, et
le contrôleur ne pourrait pas trancher.

Chaque profil porte **deux adresses distinctes** :

- `bindAddress` : celle que la socket lie, donc celle qui choisit l'interface ;
- `announcedAddress` : celle que le pair verra dans le SDP.

Les deux sont égales, **sauf** pour `publicv4` derrière NAT. Un `bindAddress`
**vide** n'est pas une panne : c'est l'écoute sur toutes les interfaces, le cas
nominal d'une adresse annoncée qui vit sur le routeur. Le rendu texte l'affiche
`*` pour cette raison.

`source` dit d'où vient l'adresse : `"manual"` (`public_ip`, `internal_ip`),
`"interface"` (`public_if`, `internal_if`), ou `"hostname"` (rien n'est
configuré). Elle vaut `""` pour un profil indisponible. `interface` nomme
l'interface lue, et vaut `""` hors `"interface"`. Le rendu texte affiche les
deux après l'adresse annoncée, par exemple `interface eth0`.

C'est la même table que celle lue par les jambes RTP et par la méthode
`GetNetworkProfiles`, pas une copie. Modèle complet pour l'exploitant :
`NETWORK-CONFIGURATION.md`.

### 3.5 `eventQueueExpiresSecs` est un contrat

C'est le délai (`[events] queue_expires_secs`, 60 s par défaut) au bout duquel une
file d'événements **sans lecteur** est détruite, avec les conférences et les
sessions JSR-309 qui la référencent.

Le contrôleur doit le lire : son long-poll est sa **preuve de vie**. `0` signifie
que l'expiration est désarmée.

### 3.6 `websocketUrl`

L'URL que le serveur délivre réellement aux participants : schéma `ws`/`wss`
selon `[websocket] secure`, hôte = adresse annoncée par défaut, surchargée par
`[websocket] host`. Même résolution que celle qui signe les URL des
participants. **Vide** si aucune adresse n'est annonçable.

### 3.7 `hardware.vaapi`

Le device VAAPI partagé est sondé une fois au démarrage. Ce champ dit si la
sonde a abouti. Décodage, encodage et composition de mosaïque dérivent tous de
ce même device.

La clé `[media] hwaccel = false` éteint l'accélération matérielle. Le device n'est alors
même pas créé, et ce champ vaut `false`, même sur une machine équipée d'un GPU.
Elle sert quand le driver VAAPI se comporte mal. Exemple : sur Iris Xe avec le
driver iHD et libavcodec 62, `h264_vaapi` arrête le processus.

`false` se lit donc de deux façons : GPU éteint par la configuration, ou device introuvable. Le
log de démarrage distingue les deux.

### 3.8 Une capacité n'est pas un usage

`vaapi` dit qu'un GPU est **disponible**. Les cinq compteurs qui suivent disent
ce qui s'en sert **vraiment**. La distinction n'est pas théorique : le repli du
matériel vers le logiciel est **silencieux par conception**
(`FfVideoEncoder::FallbackToSoftware`). Un appel peut donc réussir de bout en
bout, GPU présent, sans qu'une seule image soit encodée par lui.

| Champ | Sens |
|---|---|
| `videoEncoders` | encodeurs vidéo ouverts à cet instant |
| `videoEncodersHw` | ... dont matériels. Toujours ≤ `videoEncoders` |
| `videoDecoders` | décodeurs vidéo ouverts à cet instant |
| `videoDecodersHw` | ... dont la dernière image rendue est une surface GPU. Toujours ≤ `videoDecoders` |
| `hwFallbacks` | replis matériel → logiciel depuis le démarrage, **cumulatif** |

Les quatre premiers sont une photo : ils montent et descendent avec les appels.
Une renégociation (changement de taille ou de débit) ferme puis rouvre
l'encodeur — le compteur ne doit pas dériver pour autant.

Un décodeur n'est compté matériel qu'**après sa première surface GPU**. Qu'un
device lui soit attaché ne suffit pas : libavcodec passe en logiciel sans le
dire quand le driver ne décode pas le profil du flux. Un décodeur ouvert qui n'a
encore rien rendu est donc compté logiciel.

`hwFallbacks` ne compte que les replis **subis alors qu'un device était
utilisable**. Sur une machine sans GPU, tout est logiciel : compter chaque codec
comme un repli ferait monter le compteur sans rien apprendre. Un `hwFallbacks`
qui grimpe pendant que `vaapi` vaut `true` est donc un vrai signal — le GPU est
là et quelque chose l'empêche de servir. Exemple : un décodeur qui avait un
device et rend ses images en logiciel compte un repli, une fois par épisode et
non une fois par image.

Deux cas ne sont **pas** des replis :

- un codec sans chemin VAAPI, qui ne visait pas le matériel (AV1 par libdav1d,
  encodeur VP8 par libvpx) ;
- un chemin que la sonde de démarrage a refusé : c'est une décision connue, pas
  un incident (`docs/conception/HWACCEL-SONDE/SPEC.md` §5).

Ce que ces compteurs ne disent pas : **quel** appel tourne sur GPU. Ils sont
globaux au processus.

### 3.9 `speech` : le client du speech-server

Le mediaserver demande la reconnaissance et la synthèse vocales à
`speech-server` (SPEC `docs/conception/SPEECH-PROCESSOR/SPEC.md` §5). Ce bloc
dit si ce service est joignable **d'ici**, ce que le contrôleur doit savoir
avant de demander une transcription.

- `configured` : `false` sans `[speech] url`. Les URL et compteurs sont alors
  vides, `lastFailure` vaut `null`, et seuls les relais d'un SpeechProcessor
  fonctionnent.
- `available` : `true` quand la reconnaissance et la synthèse peuvent servir
  maintenant. Le mediaserver demande le `/status/general` de speech-server
  toutes les 5 s, et `checkedAt` date la dernière réponse. `available` vaut
  `false` quand le service n'est pas configuré, quand speech-server ne répond
  pas, et quand sa sonde dit Mistral en panne (`backend.mistral.state` à
  `down`). Un speech-server sans sonde, ou avant sa première sonde, compte
  comme disponible s'il répond.
- `unavailableReason` : pourquoi `available` vaut `false`, `null` sinon. Le
  texte est fait pour le journal du contrôleur, par exemple :
  `speech-server not configured ([speech] url)`,
  `speech-server not checked yet`,
  `speech-server unreachable at http://127.0.0.1:9200: Couldn't connect to server`,
  `speech-server at … refuses this mediaserver (HTTP 403): add its address to control.allow`,
  ou la raison de la sonde de Mistral, par exemple
  `Mistral refuses the API key (HTTP 401)`.
- `controlUrl` (`[speech] url`, où se demandent les jetons) et `streamingUrl`
  (`[speech] streaming_url`, où s'ouvrent les flux) ; `account`
  (`[speech] account`, vide si absent) ventile les compteurs de speech-server.
- `streams` : les flux **prêts maintenant**, par fonction. Comptés sur les flux
  eux-mêmes, pas tenus à part.
- `reopenings` : les flux revenus après une panne. `rotations` : les
  remplacements d'un flux trop vieux (55 min), au premier silence ; ils ne
  coupent rien.
- `failures` et `lastFailure` : chaque ouverture ratée (jeton refusé, port de
  streaming muet, `ready` qui n'arrive pas) ou flux perdu. Un service tombé
  donne un échec par essai de reprise (1, 2, 5, 10, puis 30 s) : le compteur
  monte, l'appel continue.

Le rendu texte reprend les mêmes faits dans une section « Speech-server ».

### 3.10 `network.publicConnectivity` : le chemin RTP public

Ce bloc dit si le média peut sortir par les adresses publiques. Il répond à une
question précise : un serveur STUN extérieur voit-il nos ports RTP à l'adresse
que nos SDP annoncent ?

La sonde est **désactivée par défaut**. On l'active avec
`[network] stun_check_secs` dans `mediaserver.toml`, par exemple `60`. Elle
interroge `[network] stun_server`. Le défaut de cette clé est un serveur
public de Google. Activer la sonde sans changer `stun_server` envoie donc une
requête à Google à chaque tour.

À chaque tour, pour chaque profil public **disponible** (`publicv4`,
`publicv6`) :

1. le nom de `stun_server` est résolu dans la famille du profil ;
2. une vraie session RTP s'ouvre sur ce profil : un port de la plage RTP, lié à
   l'adresse du profil, battu par le réacteur ;
3. la session envoie un STUN Binding Request, avec 3 essais (0,5 s, 1 s, 2 s) ;
4. l'adresse vue par le serveur est comparée à l'adresse annoncée, et le port vu
   au port local.

Une sonde dure donc au plus 3,5 s, plus la résolution du nom. Le premier tour a
lieu au démarrage du service.

Les champs du bloc :

- `enabled` : `false` quand `stun_check_secs` vaut 0. `intervalSecs` et
  `stunServer` reprennent la configuration.
- `ok` : `true` si toutes les sondes du dernier tour sont `ok`. `null` quand la
  sonde est désactivée, ou avant la fin du premier tour : une sonde éteinte
  n'est pas une panne.
- `probes` : une entrée par profil public disponible. La liste est vide avant
  la fin du premier tour.

Les valeurs de `state` :

| `state` | Ce qu'il veut dire |
|---|---|
| `ok` | Le serveur STUN voit le port RTP à l'adresse annoncée, avec le même port. |
| `unreachable` | Aucune réponse. La sortie UDP depuis la plage RTP est bloquée, ou le serveur STUN est tombé. |
| `address-mismatch` | Le serveur voit une autre adresse que celle du SDP. Exemple : l'adresse publique a changé depuis le démarrage, ou `nat` est faux. Les correspondants envoient leur média au mauvais endroit. |
| `port-translated` | Le NAT change le port. Les ports RTP annoncés dans le SDP sont donc faux. |
| `no-stun-server` | `stun_server` ne se résout pas dans la famille du profil. Exemple : un serveur sans adresse IPv6, pour `publicv6`. |
| `error` | La session RTP ne s'ouvre pas sur ce profil. |

Pour chaque sonde, `reason` explique un état autre que `ok`. Il vaut `null`
pour `ok`. `stunServer` donne l'adresse résolue. `localPort` est le port RTP
utilisé. `mappedAddress` et `mappedPort` disent ce que le serveur a vu. Ils
valent `null` sans réponse.

Ce que la sonde **ne prouve pas** :

- que le trafic **entrant** passe. Le serveur STUN répond au port qui l'a
  interrogé : la réponse traverse une association que notre envoi vient
  d'ouvrir. Un pare-feu qui filtre les entrées non sollicitées reste invisible ;
- que tous les ports de la plage sont ouverts : un seul port est tiré par tour.

La sonde ne corrige rien. L'adresse annoncée reste celle du démarrage.

Le journal (`/var/log/mcu.log`) n'écrit une ligne que quand l'état d'un profil
change. En revanche, chaque tour ouvre puis ferme une session RTP, et
`RTPSession` journalise lui-même ces étapes.

## 4. Ce que ce point ne dit pas

- **Le détail des conférences** : c'est `/status/mcu` (liste) et
  `/status/mcu/<confId>` (une conférence).
- **Les paramètres `fmtp`** négociables par codec : `CODECS.md`.
- **Les compteurs par flux** (débits, pertes, gigue) : ils n'existent pas ici.

## 5. Où c'est implémenté

| Rôle | Fichier |
|---|---|
| Collecte + les deux rendus | `mcu/src/statushandler.cpp` |
| Structure des faits publiés | `mcu/include/statushandler.h` |
| Autorité des capacités codec | `third_party/fontventa/libmedikit/codecs.cpp` |
| Compteurs d'accélération | `third_party/fontventa/libmedikit/video.cpp` (`VideoAccel`) |
| Extinction du GPU | `Pict::DisableVAAPI`, posée par `main()` sur `[media] hwaccel = false` |
| Bloc `speech` | `mcu/src/speech/speechservice.cpp` (`SpeechService::GetCounters`) |
| Bloc `network.publicConnectivity` | `mcu/src/publicconnectivity.cpp`, `RTPSession::SendStunProbe` |
| Tests | `mcu/tests/test_status.cpp` (suite `Status`), `mcu/tests/test_speech_client.cpp`, `mcu/tests/test_public_connectivity.cpp`, `third_party/fontventa/libmedikit/tests/test_video_accel.cpp` |
