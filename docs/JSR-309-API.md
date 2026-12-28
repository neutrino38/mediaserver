# API XML-RPC JSR-309 du mediaserver

Documentation de l'API XML-RPC exposée par `mcu/src/jsr309/xmlrpcjsr309.cpp`
(table de commandes `jsr309CmdList`, montée par `main.cpp` sur le gestionnaire
`JSR309Manager`).

Cette interface est le pilotage « bas niveau » du media server, calqué sur le
modèle JSR-309 (Media Server Control API). C'est elle qu'utilise le client Java
`XmlRpcMcuClient` / la couche `jsr309impl/`. Elle est la cible visée pour
l'implémentation de l'interface Mediaserveur d'un **contrôleur SIP** externe
(p. ex. le projet [elixip](https://github.com/neutrino38/elixip)), qui gère la
signalisation et le SDP en pilotant le média serveur par cette API.

> Toutes les chaînes de caractères (noms/tags) sont attendues et renvoyées en
> **UTF-8** (le serveur les repasse par un `UTF8Parser` → `std::wstring`).

---

## 1. Transport et points d'entrée HTTP

Le serveur HTTP interne écoute par défaut sur le port **8080**
(`[control] port`). Trois familles d'URL concernent JSR-309 :

| URL | Méthode | Rôle |
|-----|---------|------|
| `POST http://<host>:8080/jsr309` | XML-RPC | Appels de commande (cette API) |
| `GET  http://<host>:8080/events/jsr309/<queueId>` | HTTP *chunked* | Flux d'événements asynchrones (voir §5) |
| `ws://<host>:9090/jsr309/<sessionId>/<token>` | WebSocket | Transport média du texte sur WebSocket (`[websocket] port`, `wss://` avec `[websocket] secure = true`). Le `token` vient de `ConfigureMediaConnection` (§6.12) |

Le texte sur WebSocket va aussi dans l'**autre sens** : avec
`ConnectMediaConnection` (§6.12), c'est le mediaserver qui se connecte à l'URL
d'un pair. Il n'y a alors ni token ni URL locale.

Le `POST /jsr309` est un XML-RPC standard :

- `Content-Type: text/xml`
- `Content-Length` obligatoire
- corps = `<methodCall>` XML-RPC classique

### Codes de méthode XML-RPC (types)

Dans les signatures ci-dessous on note les types au format `xmlrpc-c` utilisé
par le serveur :

| Notation | Type XML-RPC | Sens |
|----------|--------------|------|
| `i` | `<int>` | entier 32 bits |
| `s` | `<string>` | chaîne UTF-8 |
| `b` | `<boolean>` | booléen |
| `S` | `<struct>` | structure (map clé→valeur) |
| `A` | `<array>` | tableau |

---

## 2. Format de réponse commun

**Toutes** les méthodes renvoient une structure XML-RPC avec la même enveloppe.

### Succès

```
{
  "returnCode": 1,          // int, toujours 1 en cas de succès
  "returnVal":  [ ... ]     // array, contenu dépendant de la méthode
}
```

- Pour les commandes « void » (attach, delete, start…), `returnVal` est un
  **tableau vide** `[]`.
- Pour les commandes de création / requête, `returnVal` contient les valeurs de
  retour (id créé, port, url…) — détaillé méthode par méthode.

### Erreur

```
{
  "returnCode": 0,          // int, 0 = échec
  "errorMsg":   "..."       // string, message d'erreur (anglais)
}
```

> ⚠️ Piège d'implémentation : le serveur distingue le succès de l'erreur par le
> champ **`returnCode`**, et non par une *fault* XML-RPC. Une réponse HTTP 200
> avec `returnCode: 0` est un échec applicatif. Une vraie *fault* XML-RPC
> (HTTP 500) n'arrive qu'en cas d'erreur de parsing des paramètres.

Réf. : `xmlok()` / `xmlerror()` dans `mcu/src/xmlhandler.cpp`.

---

## 3. Modèle objet et conventions

L'API est **orientée session**. La hiérarchie des objets :

```
JSR309Manager
 └── MediaSession            (sessionId)   ← conteneur racine
      ├── Endpoint           (endpointId)  ← une connexion RTP/SRTP/DTLS (audio+video+text)
      ├── Player             (playerId)    ← lecteur de fichier média
      ├── Recorder           (recorderId)  ← enregistreur
      ├── AudioMixer         (mixerId)
      │    └── AudioMixerPort (portId)
      ├── VideoMixer         (mixerId)
      │    ├── VideoMixerPort (portId)
      │    └── Mosaic         (mosaicId)    ← composition visuelle
      ├── AudioTranscoder    (transcoderId)
      ├── VideoTranscoder    (videoTranscoderId)
      └── SpeechProcessor    (spId)        ← voix et texte entre deux jambes (§6.13)
           ├── port 0 (A)    audio, texte
           └── port 1 (B)    audio, texte
```

### Conventions d'appel

- Sauf `EventQueueCreate/Delete`, `MediaSessionCreate` et
  `EndpointGetLocalCryptoDTLSFingerprint`, **le premier paramètre est toujours
  `sessionId`**.
- Les identifiants (`endpointId`, `playerId`, `mixerId`, `portId`,
  `mosaicId`, `transcoderId`…) sont des **entiers ≥ 0** attribués par le serveur
  à la création. `-1`/valeur négative signale un échec de création.
- Le modèle est celui des **joinables** JSR-309 : on crée des objets, puis on les
  **attache** (`Attach…`) entre eux par type de média. Un même flux peut être
  routé d'un endpoint vers un mixer, un player, un autre endpoint, etc.
- **Le rôle d'une jambe vidéo.** Un endpoint peut porter plusieurs flux vidéo.
  Le rôle est l'index du flux (§4) : 0 la caméra, 1 le document, 2 et au-delà
  les flux créés par `EndpointCreateVideoStream`. Les RPC qui visent une jambe
  acceptent un `role` facultatif, 0 par défaut. Il vient **en dernier, après
  tous les paramètres facultatifs** de la méthode. Exemple, pour
  `EndpointStartReceiving` : `sessionId, endpointId, media, rtpMap, offer,
  profile, role` — `offer` (struct vide si besoin) et `profile` (chaîne vide
  si besoin) doivent être présents. Un rôle que l'endpoint ne porte pas est
  une erreur. Méthodes concernées : `EndpointStartReceiving`,
  `EndpointStopReceiving`, `EndpointStartSending`, `EndpointStopSending`,
  `EndpointSetRTPProperties`, `EndpointSetLocalCryptoSDES`,
  `EndpointSetRemoteCryptoSDES`, `EndpointSetRemoteCryptoDTLS`,
  `EndpointSetLocalSTUNCredentials`, `EndpointSetRemoteSTUNCredentials`,
  `EndpointAddICECandidate`, `EndpointStartRTPTimeout`,
  `EndpointRequestUpdate`, `GetMediaCandidates`, `EndpointAttachToEndpoint`,
  `EndpointDettach`, `EndpointAttachToVideoMixerPort`,
  `VideoMixerPortAttachToEndpoint`.

### Cycle de vie type d'un appel (résumé)

1. `EventQueueCreate` → `queueId, sourceName`
2. `MediaSessionCreate(tag, queueId)` → `sessionId`
3. `EndpointCreate(sessionId, name, audio, video, text)` → `endpointId`
4. Sécurité : `EndpointSetLocalCryptoSDES` / `EndpointSetRemoteCryptoSDES` ou
   DTLS / STUN selon le transport.
5. `EndpointStartReceiving(sessionId, endpointId, media, rtpMap[, offer[, profile]])` → port local
   d'écoute **et** `fmtp` par PT accepté (`returnVal[1]`, à publier dans le SDP
   local). Précéder au besoin d'`EndpointSetRTPProperties(codec.*)` pour piloter
   le `fmtp` local (voir `CODECS.md`).
6. `EndpointStartSending(sessionId, endpointId, media, ip, port, rtpMap[, profile])` (à
   partir du SDP distant).
7. Attaches média (vers un autre endpoint, un mixer, un player, un transcoder…).
8. `EndpointStartRTPTimeout(…, timeoutMs)` **après émission du SDP answer** pour
   armer la surveillance d'inactivité.
9. Fermeture : `EndpointStopSending` / `EndpointStopReceiving` /
   `EndpointDelete`, puis `MediaSessionDelete`, puis `EventQueueDelete`.

Un `SpeechProcessor` (§6.13) se crée **avant** ses attaches (étape 7) et se
supprime **avant** les endpoints qu'il relie (étape 9).

> 📎 Le déroulé **détaillé** entrant / sortant, avec la correspondance
> SDP offer/answer ↔ RPC (ordre exact, crypto, ICE, armement du watchdog,
> re-INVITE, terminaison), est en **§9**. C'est la référence à suivre pour
> implémenter le contrôleur SIP.

---

## 4. Énumérations

Valeurs entières à passer telles quelles dans les paramètres `i`.

### `MediaFrame::Type` — type de média
(`libmedikit/medkit/media.h`)

| Valeur | Nom |
|--------|-----|
| 0 | Audio |
| 1 | Video |
| 2 | Text |
| 3 | Application |

### `MediaFrame::MediaProtocol` — protocole de transport
| Valeur | Nom |
|--------|-----|
| 0 | RTP |
| 1 | RTMP |
| 2 | WS (WebSocket) |
| 3 | TCP (MSRP, BFCP…) |
| 4 | UDP |
| 5 | SCTP (data channel WebRTC, RFC 8841) |

Une jambe `SCTP` reste ICE + DTLS + UDP : seul ce qui circule à l'intérieur
change. Elle se configure par `ConfigureMediaConnection` puis
`SetupDataChannel` (§6.12).

### `MediaFrame::MediaRole` — rôle du flux vidéo

Le rôle est l'index du flux vidéo dans l'endpoint. C'est un entier, pas une
liste fermée.

| Valeur | Nom | Créé par |
|--------|-----|----------|
| 0 | VIDEO_MAIN | `EndpointCreate` |
| 1 | VIDEO_SLIDES | `EndpointCreate` |
| 2, 3, … | VIDEO_EXTRA | `EndpointCreateVideoStream` |

Un rôle supprimé n'est jamais réattribué pendant la vie de l'endpoint.

### `AudioCodec::Type`
(`third_party/fontventa/libmedikit/medkit/codecs.h`)

| Valeur | Nom |
|--------|-----|
| 0 | PCMU |
| 3 | GSM |
| 8 | PCMA |
| 9 | G722 |
| 97 | AAC |
| 98 | OPUS |
| 99 | SLIN |
| 100 | TELEPHONE_EVENT |
| 117 | SPEEX16 |
| 118 | AMR |
| 120 | AMRWB |
| 130 | NELLY8 |
| 131 | NELLY11 |

### `VideoCodec::Type`
| Valeur | Nom |
|--------|-----|
| 34 | H263_1996 |
| 103 | H263_1998 |
| 104 | MPEG4 |
| 99 | H264 |
| 100 | SORENSON |
| 106 | VP6 |
| 107 | VP8 |
| 108 | ULPFEC |
| 109 | RED |
| 110 | AV1 |

### `TextCodec::Type`
| Valeur | Nom |
|--------|-----|
| 105 | T140RED |
| 106 | T140 |

### `AppCodec::Type`
| Valeur | Nom |
|--------|-----|
| 150 | BFCP |

> **Ces tables donnent des identifiants de fil, pas des capacités.** Un codec y
> figure parce que le serveur sait le nommer, pas parce qu'il sait le traiter —
> et les deux directions ne coïncident pas (VP6 se décode, ne s'encode pas).
> Ce que le serveur sait faire, **on le lui demande** : `GET /status/general`
> rend les codecs audio et vidéo **par direction**
> (`docs/reference/status-http.md`). Ne pas en tenir une seconde liste côté
> contrôleur : une liste recopiée dérive, et le prix est connu — un appel
> AV1 ↔ AV1 mort en 488 avec un audio parfait des deux côtés.

### `Mosaic::Type` — type de composition vidéo
(`mcu/include/mosaic.h`)

| Valeur | Nom | Disposition |
|--------|-----|-------------|
| 0 | mosaic1x1 | plein écran |
| 1 | mosaic2x2 | 2×2 |
| 2 | mosaic3x3 | 3×3 |
| 3 | mosaic3p4 | 3+4 |
| 4 | mosaic1p7 | 1 grand + 7 |
| 5 | mosaic1p5 | 1 grand + 5 |
| 6 | mosaic1p1 | 1+1 |
| 7 | mosaicPIP1 | incrustation 1 |
| 8 | mosaicPIP3 | incrustation 3 |
| 9 | mosaic4x4 | 4×4 |
| 10 | mosaic1p4 | 1 grand + 4 |
| 11 | mosaic2p8 | 2+8 |

> Le paramètre `size` des mosaïques et des SetCodec vidéo est un **code de
> taille/résolution** (index d'un tableau de résolutions prédéfinies dans
> `codecs.h`, ex. CIF, VGA, HD…), pas une largeur en pixels.

---

## 5. Événements asynchrones (file d'événements)

Le serveur ne rappelle pas le client : celui-ci **récupère** les événements par
un GET HTTP long-poll / *chunked*.

### Mise en place

1. `EventQueueCreate` → `queueId` **et** `sourceName` (chemin de la file).
2. Passer ce `queueId` à `MediaSessionCreate` : les événements de la session y
   seront routés.
3. Ouvrir en parallèle `GET http://<host>:8080<sourceName>` (soit
   `…/events/jsr309/<queueId>`).

### Flux d'événements

La réponse est en `Transfer-Encoding: chunked`, `Content-Type: text/xml`. Le
serveur maintient la connexion ouverte (attente jusqu'à 30 s par cycle) et :

- envoie, pour chaque événement, une **réponse XML-RPC sérialisée**
  (`<methodResponse>` contenant le tuple de l'événement) ;
- envoie un **keep-alive** `\r\n` s'il n'y a pas d'événement dans le délai ;
- ferme le flux quand la file est détruite (`EventQueueDelete`).

Chaque événement est un tuple dont le **premier entier est le type d'événement**
(`JSR309Event::Events`).

### Le long-poll est la preuve de vie du client (expiration automatique)

⚠️ **Contrat** : le serveur considère le long-poll comme le *heartbeat* du
client. **Deux signaux** conduisent à la destruction des sessions, avec le même
délai de grâce de **60 s** (défaut, cf. `[events] queue_expires_secs`) :

1. **file toujours là, mais plus lue** pendant 60 s → le client est mort sans
   prévenir. Le serveur détruit **toutes les `MediaSession` créées avec ce
   `queueId`** (endpoints, mixers, transcoders, players, recorders et ports RTP
   compris), puis la file elle-même.
2. **file détruite (`EventQueueDelete`) alors que des sessions la référencent
   encore** → **pas de destruction immédiate** : le serveur *arme* le délai de
   grâce et ne détruit ces sessions qu'à son échéance, pour laisser au client
   une chance de se reconnecter.

Conséquences pour le client :

- **rien à faire** dans le cas normal : le long-poll est rétabli en moins d'une
  seconde après une coupure réseau, et le serveur envoie un keep-alive toutes
  les 30 s — 60 s de silence, c'est deux keep-alive manqués, donc un client
  réellement absent. Aucun ping applicatif n'est nécessaire ;
- **ouvrir le long-poll sans tarder** après `EventQueueCreate` : le délai court
  dès la création de la file. Une file jamais lue est détruite au bout du même
  délai (ce qui nettoie aussi les sondes de supervision et les appels avortés) ;
- **chaque long-poll occupe une connexion** du port de contrôle, limitées à
  `[control] max_connections` (15 par défaut). Quand toutes sont prises, plus
  aucune commande n'est servie : avec une file par appel ou par conférence,
  relever ce réglage ;
- **client à file partagée** (une seule file pour toutes ses sessions, cas du
  client Java `jsr309impl`) : les 60 s sans lecteur emportent **toutes** ses
  sessions d'un coup. C'est le comportement voulu quand le client est mort,
  mais c'est bien un changement de contrat par rapport aux versions
  antérieures, où une session orpheline survivait jusqu'au redémarrage du
  serveur ;
- **`queueId` doit désigner une file réelle** : depuis le signal 2, une session
  créée avec un `queueId` > 0 fantaisiste (jamais créé) est détruite au bout du
  délai de grâce, exactement comme une session dont la file a été supprimée.
  Seul `queueId` ≤ 0 (« pas de file ») met une session hors d'atteinte du
  nettoyage — comme il la privait déjà de ses événements ;
- l'ordre de terminaison du §9.5 (`MediaSessionDelete` avant `EventQueueDelete`)
  reste le bon usage, mais l'inverser ne détruit plus la session sur le coup ;
- aucun événement n'est émis pour signaler l'expiration : par construction, il
  n'y aurait plus personne pour le lire. La trace est côté serveur
  (`/var/log/mcu.log`, `file d'evenements <id> sans poller depuis…`,
  `armement du delai de grace`, `delai de grace ecoule`).

Le mécanisme se désarme entièrement avec `[events] queue_expires_secs = 0`
(comportement historique : aucune session n'est jamais détruite d'office, et
`EventQueueDelete` n'a aucun effet de bord).

> La même politique s'applique aux **conférences de l'API `/mcu`** (leur
> `queueId` est porté par la conférence) — voir `MCU-API.md`.

### Types d'événements

> ⚠️ **Contrat de fil** : ces codes numériques sont partagés avec le contrôleur
> SIP et les clients Java (`JSR309Event::Events`). Ils ne doivent jamais être réordonnés ni
> réutilisés. Source unique : `mcu/src/jsr309/JSR309Event.h`.

| Type | Nom | Tuple |
|------|-----|-------|
| 1 | PlayerEndOfFileEvent | `(int type, string sessionTag, string playerTag)` |
| 2 | ExternalFIRRequestedEvent | `(int type, string sessionTag, int joinableId, int media, int role)` |
| 3 | PlayerStartedEvent | `(int type, string sessionTag, string playerTag)` |
| 4 | RecorderStartedEvent | `(int type, string sessionTag, string recorderTag)` |
| 5 | RecorderStoppedEvent | `(int type, string sessionTag, string recorderTag, int reason)` |
| 6 | EndpointDisconnectedEvent | `(int type, string sessionTag, int joinableId, int media, int role)` |
| 7 | EndpointConnectedEvent | `(int type, string sessionTag, int joinableId, int media, int role)` |
| 8 | SpeechRecognizedEvent | `(int type, string sessionTag, int spId, int media, int port, string text, bool final)` |
| 9 | SpeechSynthesisStartedEvent | `(int type, string sessionTag, int spId, int media, int port, int sayId)` |
| 10 | SpeechSynthesisDoneEvent | `(int type, string sessionTag, int spId, int media, int port, int sayId, bool interrupted)` |
| 11 | SpeechActivityEvent | `(int type, string sessionTag, int spId, int media, int port, bool speaking)` |
| 12 | SpeechServiceEvent | `(int type, string sessionTag, int spId, int media, int port, string function, string state, string reason)` |

- **PlayerEndOfFileEvent** (1) : un `Player` a atteint la fin du fichier.
  `playerTag` = nom passé à `PlayerCreate`.
- **ExternalFIRRequestedEvent** (2) : un endpoint distant a demandé une image
  complète (Full Intra Request). `joinableId` = `endpointId` concerné,
  `media`/`role` selon les énumérations §4. À traiter typiquement par un
  `VideoTranscoderFPU` ou une régénération d'image clé.
- **PlayerStartedEvent** (3) : émis après un `PlayerPlay` réussi.
- **RecorderStartedEvent** (4) : émis après un `RecorderRecord` réussi.
- **RecorderStoppedEvent** (5) : émis à l'arrêt d'un enregistrement. `reason` :
  `0` = arrêt explicite (`RecorderStop`), `1` = durée max atteinte (voir
  `maxDuration` de `RecorderRecord`), `2` = silence, `3` = DTMF (2/3 non encore
  implémentés).
Les deux derniers, **6 et 7**, disent la même chose pour **deux transports** :
le média d'une jambe est établi, ou il est perdu. `joinableId` = `endpointId`,
`media`/`role` selon §4.

- **EndpointDisconnectedEvent** (6) : un média d'un endpoint est perdu.
  - **RTP** : le **watchdog d'inactivité** n'a plus reçu de paquet depuis le
    seuil armé (voir `EndpointStartRTPTimeout`, §6.7). Émis **une seule fois**
    par transition actif→inactif.
  - **Texte sur WebSocket sortant** (§6.12) : une connexion **établie** est
    tombée. Émis à **chaque** perte, puisque la reprise est indéfinie. Une
    tentative d'ouverture infructueuse, elle, ne publie rien.
- **EndpointConnectedEvent** (7) : signal **« média établi »** pour un média
  d'un endpoint.
  - **RTP** : émis **une seule fois par média et par cycle de réception**,
    lorsque **le premier paquet RTP/SRTP est reçu et validé** ET que **le
    handshake DTLS est terminé** (ou que le média n'utilise pas DTLS — le succès
    du déchiffrement SRTP garantit intrinsèquement la fin du handshake).
    Contrairement à un événement de connexion « optimiste » synthétisé par le
    contrôleur, il atteste d'un **flux média réel** : il **ne se déclenche
    jamais** sans arrivée effective de média. Il est **ré-armé** par un cycle
    `EndpointStopReceiving` → `EndpointStartReceiving` (un nouveau flux ré-émet
    l'événement).
  - **Texte sur WebSocket sortant** (§6.12) : émis à **chaque** ouverture de la
    connexion, donc à chaque reprise après une coupure.

Les événements **8 à 12** viennent d'un SpeechProcessor (§6.13).
`spId` est l'identifiant rendu par `SpeechProcessorCreate`. `port` vaut 0 (A)
ou 1 (B) : le port de la voix reconnue pour 8 et 11, le port où la synthèse
parle pour 9 et 10. `media` vaut Text (2) pour l'événement 8, Audio (0) pour
les autres.

- **SpeechRecognizedEvent** (8) : du texte reconnu dans la voix du port,
  quand `SpeechProcessorStartRecognition` a demandé `toEvents`.
  - `final = false` : les deltas arrivés depuis l'événement précédent. Au plus
    un toutes les 250 ms par port. Ils se mettent bout à bout, sans retour en
    arrière. Les derniers mots d'un énoncé peuvent n'arriver que dans le
    final.
  - `final = true` : l'**énoncé entier**. Il part quand la personne s'est tue
    700 ms, puis que le texte n'a plus bougé pendant 500 ms. C'est cette forme
    qu'un chatbot donne à son modèle de langage. Une reprise de parole avant
    ces 500 ms clôt aussi l'énoncé.
- **SpeechSynthesisStartedEvent** (9) : la première phrase d'un `Say`
  commence à sortir sur le port. `sayId` est celui que `SpeechProcessorSay` a
  rendu. `sayId = 0` : une phrase tapée sur le port source (`textSourcePort`),
  avec un événement par phrase.
- **SpeechSynthesisDoneEvent** (10) : la dernière phrase d'un `Say` est dite
  (`interrupted = false`), ou le `Say` a été coupé (`interrupted = true`) :
  `SpeechProcessorStopSpeaking`, correction du texte tapé, panne ou
  réouverture du flux, flux en panne au moment du `Say`. Un `Say` émis
  juste après `SpeechProcessorStartSynthesis`, avant que le flux soit prêt,
  attend ce flux. En revanche, un flux **perdu** clôt aussitôt les `Say` en
  cours, puis chaque `Say` émis avant son retour : rien n'est dit en retard. Une phrase refusée par
  la modération de Mistral compte comme dite, sans audio. Chaque `Say` reçoit
  exactement un événement 10.
- **SpeechActivityEvent** (11) : la VAD du port a entendu quelqu'un commencer
  (`speaking = true`) ou finir de parler (`false`, après 700 ms de silence).
  Le début n'est déclaré qu'après 250 ms de voix, sans trou de plus de
  100 ms : un souffle ou un clic dans un micro ne compte pas. Il sert au
  barge-in : le contrôleur décide s'il coupe la synthèse.
- **SpeechServiceEvent** (12) : un flux vers speech-server change d'état.
  `function` vaut `asr` ou `tts`, `state` vaut `up` ou `down`. `reason` dit
  pourquoi le flux est tombé, et reste vide pour `up`. Un `up` suit chaque
  démarrage, dès que le flux est prêt. Un `down` est émis une seule fois par
  panne : le serveur réessaie seul à 1, 2, 5, 10, puis 30 s, et publie `up`
  au retour. Une panne ne coupe jamais l'appel : seuls la reconnaissance ou la
  synthèse s'arrêtent, les relais continuent.

Réf. : `mcu/src/jsr309/JSR309Event.h`, `MediaSession.h` (events Player/Recorder),
`RTPEndpoint.cpp` (ExternalFIR / EndpointDisconnected / EndpointConnected),
`WSEndpoint.cpp` (jambe texte sortante), `SpeechProcessor.h` (8, 11, 12).

---

## 6. Référence des méthodes

Pour chaque méthode : la signature des paramètres (dans l'ordre) et le contenu
de `returnVal` en cas de succès. `returnVal = []` signifie tableau vide.

### 6.1 Files d'événements

| Méthode | Paramètres | `returnVal` |
|---------|-----------|-------------|
| `EventQueueCreate` | — | `[ int queueId, string sourceName ]` |
| `EventQueueDelete` | `i queueId` | `[]` |

`EventQueueDelete` **arme un délai de grâce sur les `MediaSession` liées à cette
file** (elles sont détruites 60 s plus tard si le client ne revient pas), et une
file que plus personne ne lit pendant 60 s est détruite avec ses sessions : voir
« Le long-poll est la preuve de vie du client » au §5.

`sourceName` est le **chemin HTTP relatif** de la file d'événements à ouvrir en
long-poll, p.ex. `"/events/jsr309/7"`. Le client doit l'utiliser tel quel
(préfixé de `http://<host>:8080`) plutôt que de reconstruire l'URL à la main.
> Compat : historiquement `returnVal` ne contenait que `[ queueId ]` ; le
> `sourceName` est un ajout (gap 6). Un client tolérant lit `returnVal[1]` s'il
> est présent, sinon retombe sur `"/events/jsr309/<queueId>"`.

### 6.2 Sessions média

| Méthode | Paramètres | `returnVal` |
|---------|-----------|-------------|
| `MediaSessionCreate` | `s tag, i queueId` | `[ int sessionId ]` |
| `MediaSessionDelete` | `i sessionId` | `[]` |

`tag` : nom lisible de la session (renvoyé dans les événements comme
`sessionTag`).

`queueId` lie la session à une file d'événements — et donc à sa durée de vie :
la session est détruite d'office si la file cesse d'être lue (§5).

### 6.3 Players (lecture de fichiers)

| Méthode | Paramètres | `returnVal` |
|---------|-----------|-------------|
| `PlayerCreate` | `i sessionId, s name` | `[ int playerId ]` |
| `PlayerOpen` | `i sessionId, i playerId, s filename` | `[]` |
| `PlayerPlay` | `i sessionId, i playerId` | `[]` |
| `PlayerSeek` | `i sessionId, i playerId, i timeMs` | `[]` |
| `PlayerStop` | `i sessionId, i playerId` | `[]` |
| `PlayerClose` | `i sessionId, i playerId` | `[]` |
| `PlayerDelete` | `i sessionId, i playerId` | `[]` |

À la création, un handler d'événement vidéo est posé : la fin de lecture émet un
`PlayerEndOfFileEvent` (§5). `PlayerPlay` émet `PlayerStartedEvent`.

### 6.4 Recorders (enregistrement)

| Méthode | Paramètres | `returnVal` |
|---------|-----------|-------------|
| `RecorderCreate` | `i sessionId, s name` | `[ int recorderId ]` |
| `RecorderRecord` | `i sessionId, i recorderId, s filename [, i maxDuration [, i waitVideo [, i echoVideo]]]` | `[]` |
| `RecorderStop` | `i sessionId, i recorderId` | `[]` |
| `RecorderDelete` | `i sessionId, i recorderId` | `[]` |
| `RecorderAttachToEndpoint` | `i sessionId, i recorderId, i endpointId, i media` | `[]` |
| `RecorderAttachToAudioMixerPort` | `i sessionId, i recorderId, i mixerId, i portId` | `[]` |
| `RecorderAttachToVideoMixerPort` | `i sessionId, i recorderId, i mixerId, i portId` | `[]` |
| `RecorderDettach` | `i sessionId, i recorderId, i media` | `[]` |

`media` = `MediaFrame::Type` (§4).

#### Médias enregistrés et choix du conteneur

**Le conteneur du fichier suit l'extension** du nom passé à `RecorderRecord` :
`.mp4`, `.mov`, `.3gp`, `.mkv`, `.mka`, `.webm`. Une extension que le serveur ne
sait pas muxer fait **échouer `RecorderRecord`** ; il n'y a pas de conteneur par
défaut.

Ce choix décide de ce qui s'enregistre **sans transcodage**, car chaque muxer a
ses codecs :

Les colonnes listent les codecs **reçus en RTP** qui atteignent le fichier sans
être retouchés.

| Conteneur | Audio tel quel | Vidéo tel quel | Texte |
|---|---|---|---|
| `.mp4` | Opus | H.264, MPEG-4, AV1 | `tx3g` |
| `.mov` | PCMU, PCMA, L16 | H.264, MPEG-4, H.263, AV1 | `tx3g` |
| `.3gp` | aucun | H.264, MPEG-4, H.263 | `tx3g` |
| `.mkv`, `.mka` | PCMU, PCMA, L16, G.722, Opus | H.264, MPEG-4, H.263, VP8, AV1 | `S_TEXT/UTF8` |
| `.webm` | Opus | VP8, AV1 | aucun |

- **Vidéo** : jamais transcodée. Un codec absent de la colonne = **pas de piste
  vidéo** dans le fichier (trace `le conteneur … ne porte pas la vidéo …`).
- **Audio** : tout le reste est **transcodé en AAC-LC** à la fréquence du
  décodeur (Opus → AAC mono 48 kHz), ce que portent tous les conteneurs sauf
  `.webm` — là, un appel non-Opus donne un fichier **sans piste audio**.
- **Texte** : T.140 écrit en piste de sous-titres, sauf en `.webm`.

Conséquences pratiques :

- un appel **PCMU en `.mp4`** est transcodé en AAC (ce muxer refuse tous les
  codecs télécom) ; le même appel en **`.mkv`** est enregistré tel quel ;
- un appel **VP8** ne s'enregistre qu'en `.mkv` ou `.webm` ;
- l'**AMR** est toujours transcodé, même là où le conteneur l'accepterait : un
  paquet AMR peut porter plusieurs trames (voir `CODECS.md`).

L'enregistrement vidéo démarre à la **première I-frame** reçue ; le serveur en
réclame une à la source tant qu'elle n'est pas arrivée. Pour le texte, la
redondance **T140RED (RFC 4103)** est décodée (récupération des paquets perdus)
et les keepalives (BOM UTF-8, trames vides) sont filtrés ; les timestamps sont
recalés sur l'axe temps de l'enregistrement.

> **Les `RecorderAttachTo…` doivent précéder `RecorderRecord`.** Le fichier
> déclare toutes ses pistes avant d'écrire sa première trame — le format ne
> permet pas d'en ouvrir une ensuite. Un média attaché **après** le début de
> l'enregistrement n'a donc aucune piste où aller, et il est perdu sans erreur.
> Le serveur laisse 2 s à l'audio et à la vidéo attachés pour livrer leur
> premier paquet (c'est lui qui porte le codec) ; passé ce délai, le fichier
> s'écrit sans eux.

#### Paramètres optionnels de `RecorderRecord`

- **`maxDuration`** (4e, ms, `0`/absent = illimité) : à expiration,
  l'enregistrement est arrêté automatiquement et un
  `RecorderStoppedEvent(reason=1)` est émis.
- **`waitVideo`** (5e, `0`/`1`, défaut `1`) : si `1`, audio et texte sont
  **jetés tant que la première I-frame vidéo n'est pas arrivée** (les pistes
  démarrent ensemble). Mettre `0` pour enregistrer audio/texte immédiatement.
  **Désactivation automatique** : si aucune source vidéo n'est attachée au
  recorder, ou si la vidéo attachée n'a pas été négociée (pas de
  `EndpointStartReceiving(Video)`), le serveur force `waitVideo=0` de lui-même
  — sinon le fichier resterait vide. Trace : `Recorder: no negotiated video
  source, disabling waitVideo`.
- **`echoVideo`** (6e, `0`/`1`, défaut `0`) : le Recorder **renvoie en écho
  chaque paquet vidéo reçu vers l'endpoint source** (l'appelant se voit pendant
  qu'il s'enregistre). L'écho s'éteint au `RecorderStop`. **Prérequis côté
  client** : `EndpointStartSending(Video)` doit avoir été appelé **avant**
  `RecorderRecord` (sinon chaque paquet est refusé avec la trace `trying to
  send packet on an inactive RTP EP`), et la carte de codecs d'émission doit
  contenir le PT vidéo reçu. Sans effet si la source du média vidéo n'est pas
  un endpoint (port de mixer).

#### Événements et conseils d'intégration

- `RecorderRecord` réussi émet `RecorderStartedEvent` ; `RecorderStop` émet
  `RecorderStoppedEvent(reason=0)` (voir §5).
- **Ne pas armer `EndpointStartRTPTimeout` sur le média Text** pendant un
  enregistrement : le T.140 n'émet que pendant la frappe, un silence de
  quelques secondes est normal et déclencherait un faux
  `EndpointDisconnectedEvent`.

Séquence type « enregistrement de message » (vidéo négociée) :

```
EndpointStartReceiving(Audio|Video|Text)   # cartes PT -> codec
EndpointStartSending(Video, ip, port, map) # requis pour l'écho
RecorderCreate / RecorderAttachToEndpoint (Audio, Video, Text)
RecorderRecord(sessionId, recId, "msg.mp4", maxDuration, 1, 1)
... RecorderStoppedEvent ou RecorderStop ...
RecorderDettach ×3 / RecorderDelete
```

### 6.5 Endpoints — cycle de vie et attaches

| Méthode | Paramètres | `returnVal` |
|---------|-----------|-------------|
| `EndpointCreate` | `i sessionId, s name, b audioSupported, b videoSupported, b textSupported [, b bundle]` | `[ int endpointId ]` |
| `EndpointCreateVideoStream` | `i sessionId, i endpointId` | `[ int role ]` |
| `EndpointDeleteVideoStream` | `i sessionId, i endpointId, i role` | `[]` |
| `EndpointDelete` | `i sessionId, i endpointId` | `[]` |
| `EndpointGetStatistics` | `i sessionId, i endpointId` | `[ stats… ]` (voir §7) |
| `EndpointAttachToPlayer` | `i sessionId, i endpointId, i playerId, i media` | `[]` |
| `EndpointAttachToEndpoint` | `i sessionId, i endpointId, i sourceId, i media [, i role]` | `[]` |
| `EndpointAttachToAudioMixerPort` | `i sessionId, i endpointId, i mixerId, i portId` | `[]` |
| `EndpointAttachToVideoMixerPort` | `i sessionId, i endpointId, i mixerId, i portId [, i role]` | `[]` |
| `EndpointAttachToAudioTranscoder` | `i sessionId, i endpointId, i transcoderId` | `[]` |
| `EndpointAttachToVideoTranscoder` | `i sessionId, i endpointId, i videoTranscoderId` | `[]` |
| `EndpointDettach` | `i sessionId, i endpointId, i media [, i role]` | `[]` |

`EndpointAttachToEndpoint` : `sourceId` est l'endpoint source dont on route le
média `media` vers `endpointId`. Avec `role`, c'est le flux de ce rang de la
source qui va au flux de même rang de `endpointId`. Un B2BUA relaie donc N
flux vidéo par N appels, un par rang, dans chaque sens.

#### `bundle` — un seul transport pour toutes les jambes

Avec `bundle` vrai (RFC 8843), toutes les jambes de l'endpoint partagent le
transport de la jambe audio. Elle existe alors même si `audioSupported` est
faux. Conséquences :

- `EndpointStartReceiving` et `GetMediaCandidates` rendent **le même port et
  la même adresse** pour toutes les jambes, flux créés par
  `EndpointCreateVideoStream` compris ;
- les réglages de transport (DTLS, SDES, STUN, candidats ICE, profil
  d'adressage, adresse de `EndpointStartSending`) peuvent arriver sur
  n'importe quelle jambe. Le premier configure le transport, les suivants
  sont ignorés. Un candidat ICE va toujours au transport ;
- chaque jambe reçoit par `EndpointSetRTPProperties` la propriété `mid` (la
  valeur de `a=mid`), l'extmap `urn:ietf:params:rtp-hdrext:sdes:mid` si
  l'offre le porte, et `remote-ssrc` si l'offre annonce un `a=ssrc`, **avant**
  `EndpointStartReceiving`. Le serveur répartit les paquets par MID, puis par
  SSRC, puis par payload type propre à une seule jambe ; un paquet qu'aucune
  règle n'attribue est jeté ;
- la jambe audio ne peut pas changer de transport
  (`ConfigureMediaConnection`) : elle porte les autres.

#### `EndpointCreateVideoStream` — un flux vidéo de plus

Crée une jambe vidéo de rôle ≥ 2 (un écran partagé, une seconde caméra), et
rend son rôle. La jambe se configure ensuite comme les autres, avec ce rôle.
`EndpointDeleteVideoStream` la supprime ; les rôles 0 et 1 ne se suppriment
pas. `EndpointDelete` emporte tous les flux.

### 6.6 Endpoints — sécurité (SRTP / DTLS / ICE-STUN)

| Méthode | Paramètres | `returnVal` |
|---------|-----------|-------------|
| `EndpointSetLocalCryptoSDES` | `i sessionId, i endpointId, i media, s suite, s key` | `[]` |
| `EndpointSetRemoteCryptoSDES` | `i sessionId, i endpointId, i media, s suite, s key` | `[]` |
| `EndpointSetRemoteCryptoDTLS` | `i sessionId, i endpointId, i media, s setup, s hash, s fingerprint` | `[]` |
| `EndpointGetLocalCryptoDTLSFingerprint` | `s hash` | `[ string fingerprint ]` |
| `EndpointSetLocalSTUNCredentials` | `i sessionId, i endpointId, i media, s username, s pwd` | `[]` |
| `EndpointSetRemoteSTUNCredentials` | `i sessionId, i endpointId, i media, s username, s pwd` | `[]` |

- `suite` SDES : ex. `AES_CM_128_HMAC_SHA1_80`. `key` : clé base64 du SDP.
- `EndpointGetLocalCryptoDTLSFingerprint` : `hash` ∈ {`sha-1`, `sha-256`}
  (insensible à la casse). **Ne prend pas de `sessionId`** — c'est un service
  global de certificat DTLS. Renvoie une chaîne fingerprint pour le SDP local.
- DTLS `setup` : `active` / `passive` / `actpass` ; `hash` : nom d'algo du
  fingerprint distant ; `fingerprint` : empreinte du SDP distant.
- **`setup` = rôle DTLS du pair** (tel que reçu dans le SDP distant). Le serveur en
  **déduit son rôle local (inverse)** — cf. RFC 5763 :

  | `setup` distant | rôle local du serveur | comportement |
  |-----------------|-----------------------|--------------|
  | `active`  | **passive** (serveur DTLS) | attend le ClientHello du pair (comportement historique, inchangé) |
  | `passive` | **active** (client DTLS)   | le serveur **émet le ClientHello** dès qu'une destination est connue |
  | `actpass` | **passive** (serveur DTLS) | défaut serveur ; le contrôleur doit résoudre `actpass` avant l'appel |

  En rôle **client** (`setup=passive`), le handshake démarre dès qu'une destination
  d'envoi existe : soit à `EndpointStartSending` (adresse du pair), soit — si
  `SetRemoteCryptoDTLS` arrive après — immédiatement. **Les deux ordres d'appel
  (`SetRemoteCryptoDTLS` avant/après `StartSending`) sont supportés.** Le ClientHello
  est retransmis selon le backoff DTLS jusqu'à réponse ; un échec/expiration emprunte
  le **chemin d'erreur transport** (`EndpointDisconnectedEvent`, type 6). Utile face à
  un pair **ICE-lite + DTLS-passive** (autre gateway) qui n'initie ni STUN ni DTLS.
- **SRTP implicite** : appeler `EndpointSetRemoteCryptoDTLS` (comme
  `EndpointSetLocalCryptoSDES` / `EndpointSetRemoteCryptoSDES`) **arme SRTP de
  lui-même** (chiffrement + déchiffrement). La propriété RTP `"secure"` **n'est pas
  requise** et n'est plus consultée : un contrôleur peut l'omettre ; s'il l'envoie
  encore (legacy), c'est un no-op inoffensif.
- **`EndpointSetRemoteSTUNCredentials` — checks STUN sortants** : une fois les
  **credentials distantes** posées **et** `EndpointStartSending` appelé (destination
  connue), l'endpoint **émet des binding requests STUN** vers la destination
  d'envoi, avec `USERNAME = "<ufrag distant>:<ufrag local>"`, `MESSAGE-INTEGRITY`
  clé = mot de passe **distant**, et les attributs `ICE-CONTROLLING` +
  `USE-CANDIDATE` (nomination agressive). Il **retransmet** (backoff 250 ms → 1,5 s)
  jusqu'à recevoir une **binding response** valide, qui confirme la connectivité
  (et fait cesser les émissions). Indispensable face à un pair **ICE-lite** (autre
  gateway) qui répond aux checks mais n'en initie jamais. Le traitement des checks
  **entrants** (rôle serveur / navigateur) est inchangé, et un check entrant valide
  confirme aussi la connectivité (aucune régression ; émission inoffensive vers un
  pair full qui répond immédiatement). La paire ainsi validée **tient la cible
  d'envoi** : un `EndpointStartSending` ultérieur ne la remplace pas par l'adresse
  annoncée (cf. `MCU-API.md`, `StartSending`). Un **mot de passe différent** la
  périme — c'est un redémarrage ICE ; les mêmes credentials reposés ne changent rien.

### 6.7 Endpoints — média RTP (send / receive)

| Méthode | Paramètres | `returnVal` |
|---------|-----------|-------------|
| `EndpointSetRTPProperties` | `i sessionId, i endpointId, i media, S properties` | `[]` |
| `EndpointStartSending` | `i sessionId, i endpointId, i media, s sendIp, i sendPort, S rtpMap [, s profile]` | `[]` |
| `EndpointStopSending` | `i sessionId, i endpointId, i media` | `[]` |
| `EndpointStartReceiving` | `i sessionId, i endpointId, i media, S rtpMap [, S offer [, s profile]]` | `[ int recvPort, S fmtpByPt ]` |
| `EndpointStopReceiving` | `i sessionId, i endpointId, i media` | `[]` |
| `EndpointRequestUpdate` | `i sessionId, i endpointId, i media` | `[]` |
| `EndpointAddICECandidate` | `i sessionId, i endpointId, i media, s candidate` | `[]` |
| `EndpointStartRTPTimeout` | `i sessionId, i endpointId, i media, i timeoutMs` | `[]` |

- **`profile`** (dernier paramètre des deux méthodes, **optionnel**) : le
  **profil d'adressage** de cette jambe. Voir §6.7 bis.

- **`rtpMap`** : struct XML-RPC dont **chaque clé est un payload type** (chaîne,
  ex. `"96"`) et **chaque valeur est un code codec entier** (`i`) selon
  `AudioCodec::Type` / `VideoCodec::Type` / `TextCodec::Type`. Exemple :
  `{ "0": 0, "8": 8, "101": 100 }` (PCMU, PCMA, telephone-event).
- **`offer`** (`EndpointStartReceiving`, 5ᵉ paramètre, **optionnel** — P8a) : les
  attributs codec de l'offre SDP, ceux que la `rtpMap` ne peut pas transporter.
  Même contrat que le `StartReceiving` de l'API MCU (`MCU-API.md`). Un seul
  membre aujourd'hui :

  ```
  offer = { "fmtp": { "<pt>": "<paramètres>" } }
  ```

  Les valeurs sont les paramètres **seuls** — exactement ce qui suit
  `a=fmtp:<pt> `, sans le préfixe ni le numéro de PT. Les clés sont les PT **de
  l'offre**. La résolution est **par payload type** : une offre navigateur
  énumère le même H.264 sous plusieurs PT pour décrire autant de couples
  (`profile-level-id`, `packetization-mode`), et chacun est répondu avec le
  sien (RFC 6184 §8.2.2) — là où le canal `codec.<nomCodec>.fmtp` (ci-dessous)
  écrase tout au dernier écrivain, une propriété par *codec*. Un `offer`
  illisible ne coûte pas l'appel : le serveur le journalise et négocie contre
  sa seule configuration ; un fmtp portant un PT absent de la `rtpMap` est
  ignoré. Ancien contrôleur = paramètre absent, signature `(iiiS)` inchangée.

  > C'est le contrôleur qui parse le SDP, jamais le serveur : passer le SDP brut
  > mettrait ici un **second parseur SDP**, à une release de divergence du
  > premier.
- **`properties`** (`EndpointSetRTPProperties`) : struct XML-RPC clé→valeur, les
  deux **chaînes**. Deux familles de clés cohabitent :
  - **transport** (rtcp-mux, ssrc, tmmbr, extensions, `rtpTimeout`, `natLatch`…) :
    appliquées à la session RTP ;
  - **codec** (préfixe `codec.`, ex. `codec.h264.profile-level-id`,
    `codec.opus.useinbandfec`) : depuis la phase 4 de `nego_fmtp.md`, elles sont
    **routées vers le stockage local de l'endpoint** et consommées par le
    négociateur pour dériver le `fmtp` local (voir `CODECS.md` pour la liste des
    clés par codec). La session RTP les ignore.
- `EndpointStartReceiving` renvoie (§5.2 de `nego_fmtp.md`, **livré phase 4**) :
  - `returnVal[0]` = **port local** ouvert à publier dans le SDP local (inchangé,
    clients actuels OK) ;
  - `returnVal[1]` = struct `{ "<pt>": "<paramètres fmtp>" }` listant **chaque
    payload type réellement accepté** issu du `rtpMap` d'entrée. Le serveur est
    **autoritatif** : le contrôleur SIP reconstruit la m-line et les `a=fmtp`
    directement à partir de cette struct. Règles :
    - **présence de la clé = PT accepté** ; **absence de la clé = PT filtré**
      (non supporté par le serveur). C'est ainsi que le contrôleur déduit les
      PT retenus.
    - la valeur est le corps du `fmtp` **seul** — exactement ce qui suit
      `a=fmtp:<pt> ` dans le SDP, **sans** le préfixe `a=fmtp:` ni le numéro de PT.
    - un codec **sans `fmtp`** (PCMU, PCMA, G722, T140…) est **présent** avec la
      valeur **chaîne vide `""`**.
    - un codec **avec `fmtp`** porte la chaîne complète, ex.
      `"profile-level-id=42801f;packetization-mode=1"` (H264).
    - cas particuliers : `telephone-event` → sa plage de tonalités (ex. `"0-16"`) ;
      `red` / T140RED → la liste de redondance référençant le PT T.140 accepté
      (ex. `"106/106/106"`), cohérente avec la numérotation des PT acceptés.
- `EndpointRequestUpdate` : force une mise à jour / image clé (FIR) vers ce
  média.

> Compat : historiquement `returnVal` ne contenait que `[ recvPort ]` ; la struct
> `fmtpByPt` est un ajout **strictement additif**. Un client qui ne lit que
> `returnVal[0]` (le port) n'est pas impacté ; un client tolérant lit
> `returnVal[1]` pour construire ses `a=fmtp` et déduire les PT acceptés.

> 🔷 **Négociation entrante (`fmtp` distant).** Deux canaux :
> le paramètre **`offer` d'`EndpointStartReceiving`** (P8a, ci-dessus) — **par
> payload type**, consommé par le négociateur pour dériver le `fmtpByPt`
> répondu, à préférer — et la clé `codec.<nomCodec>.fmtp` via
> `EndpointSetRTPProperties` (p. ex.
> `codec.h264.fmtp = "profile-level-id=42e01f;packetization-mode=1"`), **par
> codec**, lue en repli quand `offer` ne dit rien pour un PT. Envoyer les deux
> est légal ; à PT couvert par `offer`, `offer` gagne.
>
> **Émission bornée — livré (2026-08-06, phase 5 de `nego_fmtp.md`)** : les
> `effectiveProps` issues de la négociation atteignent automatiquement le
> producteur attaché à l'endpoint (`VideoTranscoder`, `AudioTranscoder`, ports
> de mixer) — poussées à la négociation, à l'attach et à `StartSending`, quel
> que soit l'ordre des appels ; l'encodeur (ré)ouvre avec elles. H.264 :
> `profile-level-id` et `packetization-mode` du pair (mode 0 ⇒ slices bornées
> au payload RTP + encodeur logiciel). Opus : `useinbandfec`/`usedtx`/`cbr`/
> `maxaveragebitrate` déclarés par le pair. Un player ou un relais B2B n'a pas
> d'encodeur : sans objet. Le contrôleur n'a **rien à faire** au-delà de
> fournir le fmtp distant (`offer` ou `codec.<x>.fmtp`).
> Cf. §9.7 pour l'ordre d'appel exact selon le sens de l'appel.
- **`EndpointAddICECandidate`** (trickle ICE, Niveau 1) : `candidate` est une
  ligne d'attribut SDP `candidate:` (avec ou sans le préfixe `candidate:`), p.ex.
  `candidate:1 1 UDP 2130706431 192.168.1.5 54321 typ host`. Le serveur ne
  retient que la composante **RTP (1) UDP** de type `host`/`srflx` et, si sa
  priorité dépasse celle du candidat courant, **reconfigure la cible d'envoi**.
  À appeler pour chaque candidat arrivant *après* le SDP initial. Combiné à
  l'apprentissage d'adresse par STUN entrant. (Il n'y a pas d'agent ICE complet :
  pas d'appairage ni de connectivity checks priorisés.)
- **`EndpointStartRTPTimeout`** (watchdog d'inactivité RTP) : `timeoutMs > 0`
  **arme** le watchdog (seuil en ms) ; `timeoutMs == 0` le **désarme**. À armer
  **juste après l'émission du SDP answer** (voir call flow §9) : le chrono part
  de cet instant, ce qui évite les faux positifs pendant la sonnerie et détecte
  aussi le cas « appel répondu mais aucun média reçu ». Le dépassement émet un
  `EndpointDisconnectedEvent` (type 6). Désarmer sur mise en attente
  (`sendonly`/hold) puis ré-armer à la reprise. La propriété RTP `rtpTimeout`
  (via `EndpointSetRTPProperties`) ne fait que **pré-régler le seuil** sans
  armer.


### 6.7 ter `GetNetworkProfiles`

Les adresses que le serveur peut employer, et celle qu'il emploie par défaut.
Aucun paramètre — c'est une propriété du serveur, pas d'une session.

| Méthode | Paramètres | `returnVal` |
|---------|-----------|-------------|
| `GetNetworkProfiles` | — | `[ { name, available, announced, bind, default, source, interface }, … ]` (les quatre profils) |

`bind` vaut `""` quand le serveur écoute sur toutes les interfaces ; `announced`
est ce qu'il faut publier dans le SDP. `source` vaut `"manual"`, `"interface"`
ou `"hostname"`, et `""` pour un profil indisponible. `interface` nomme
l'interface lue quand `source` vaut `"interface"`. Même méthode, même contrat
que côté MCU (`MCU-API.md` §6.7).

> **À interroger, plutôt qu'à recopier** : un profil indisponible est refusé à
> l'appel, donc le contrôleur doit savoir *avant* ce qu'il peut demander. La liste
> écrite côté contrôleur serait une copie, et elle dériverait.

### 6.7 bis Profils d'adressage (`profile`)

Le serveur peut porter jusqu'à **quatre adresses**, et c'est le contrôleur qui
dit laquelle employer, **appel par appel** :

| Profil | Côté | Famille |
|---|---|---|
| `publicv4` | publique (extérieur) | IPv4, éventuellement **nattée** |
| `publicv6` | publique | IPv6, jamais nattée |
| `internalv4` | interne (réseau de service) | IPv4, **RFC 1918 exigée** |
| `internalv6` | interne | IPv6, ULA ou unicast global |

Chaque profil porte **deux adresses** : celle que le serveur **lie** (donc
l'interface qu'il emprunte) et celle qu'il **annonce** — la ligne `c=` du SDP et
les candidats rendus par `GetMediaCandidates`. Elles ne diffèrent que
pour `publicv4` derrière NAT. **Configuration serveur** (`[network] public_ip`, `nat`,
`internal_ip`, `default_profile`, par cas d'usage) :
`NETWORK-CONFIGURATION.md`.

Règles du contrat, identiques à celles de l'API MCU (`MCU-API.md` §6.7 bis) :

- **paramètre facultatif, en fin de liste** : XML-RPC est positionnel, c'est la
  seule position qui ne casse aucun appelant. Un contrôleur qui l'ignore obtient
  exactement le comportement d'avant ;
- **absent ou vide ⇒ profil par défaut** (`publicv4`, sauf `[network] default_profile`) ;
- **profil inconnu, indisponible, ou en désaccord avec celui déjà fixé sur cette
  jambe ⇒ échec** (`xmlerror`), jamais un repli silencieux : un repli enverrait
  le média par la mauvaise interface sans que rien ne le dise, et le contrôleur
  ne pourrait pas retomber sur un autre profil ;
- **le profil se fixe une fois par jambe** : `EndpointStartSending` et
  `EndpointStartReceiving` doivent porter le même (le répéter est un no-op). En
  RTP symétrique la socket est la même dans les deux sens, et la relier en cours
  d'appel changerait le port publié dans le SDP ;
- **poser le profil avant de publier le port** : le serveur l'applique au moment
  du `Start*` qui le porte, et c'est ce qui alloue le port rendu par
  `EndpointStartReceiving`.

Une règle propre à cette API : **un média sans session RTP accepte le profil et
ne l'applique pas**. Le cas est celui du texte sur WebSocket
(`ConfigureMediaConnection` avec `protocol = 2`). Ce port écoute sur le serveur
WebSocket global, réglé au démarrage par `[websocket] host` et
`[websocket] port`, et cette adresse prime sur celle du profil (§6.12). Il n'y a
donc rien à y appliquer. Le contrôleur pose le même profil sur toutes les pattes
de la jambe, texte compris, sans avoir à traiter le texte à part.

`GetMediaCandidates` suit le profil de la jambe : l'URL rendue porte
l'adresse annoncée du profil, et un littéral IPv6 y est **encadré de crochets**
(RFC 3986 §3.2.2) — jamais dans un `c=` ni un `a=candidate:`, où les champs sont
séparés par des espaces.

> Un `internalv4` ne peut être demandé que si `[network] internal_ip` est renseigné au
> démarrage : le serveur ne devine pas ses réseaux. Pour savoir ce qui est
> disponible, **le demander au serveur** avec `GetNetworkProfiles` (§6.7 ter)
> plutôt que de le déclarer côté contrôleur — une liste recopiée dérive.


### 6.8 Audio mixers

| Méthode | Paramètres | `returnVal` |
|---------|-----------|-------------|
| `AudioMixerCreate` | `i sessionId, s name` | `[ int mixerId ]` |
| `AudioMixerDelete` | `i sessionId, i mixerId` | `[]` |
| `AudioMixerPortCreate` | `i sessionId, i mixerId, s name` | `[ int portId ]` |
| `AudioMixerPortSetCodec` | `i sessionId, i mixerId, i portId, i codec` | `[]` |
| `AudioMixerPortDelete` | `i sessionId, i mixerId, i portId` | `[]` |
| `AudioMixerPortAttachToEndpoint` | `i sessionId, i mixerId, i portId, i endpointId` | `[]` |
| `AudioMixerPortAttachToPlayer` | `i sessionId, i mixerId, i portId, i playerId` | `[]` |
| `AudioMixerPortDettach` | `i sessionId, i mixerId, i portId` | `[]` |

`codec` = `AudioCodec::Type` (§4).

### 6.9 Video mixers et mosaïques

| Méthode | Paramètres | `returnVal` |
|---------|-----------|-------------|
| `VideoMixerCreate` | `i sessionId, s name` | `[ int mixerId ]` |
| `VideoMixerDelete` | `i sessionId, i mixerId` | `[]` |
| `VideoMixerPortCreate` | `i sessionId, i mixerId, s name, i mosaicId` | `[ int portId ]` |
| `VideoMixerPortDelete` | `i sessionId, i mixerId, i portId` | `[]` |
| `VideoMixerPortSetCodec` | `i sessionId, i mixerId, i portId, i codec, i size, i fps, i bitrate, i intraPeriod` | `[]` |
| `VideoMixerPortAttachToEndpoint` | `i sessionId, i mixerId, i portId, i endpointId [, i role]` | `[]` |
| `VideoMixerPortAttachToPlayer` | `i sessionId, i mixerId, i portId, i playerId` | `[]` |
| `VideoMixerPortDettach` | `i sessionId, i mixerId, i portId` | `[]` |
| `VideoMixerMosaicCreate` | `i sessionId, i mixerId, i comp, i size` | `[ int mosaicId ]` |
| `VideoMixerMosaicDelete` | `i sessionId, i mixerId, i mosaicId` | `[]` |
| `VideoMixerMosaicSetSlot` | `i sessionId, i mixerId, i mosaicId, i num, i portId` | `[]` |
| `VideoMixerMosaicSetCompositionType` | `i sessionId, i mixerId, i mosaicId, i comp, i size` | `[]` |
| `VideoMixerMosaicSetOverlayPNG` | `i sessionId, i mixerId, i mosaicId, s overlayPath` | `[]` |
| `VideoMixerMosaicResetOverlay` | `i sessionId, i mixerId, i mosaicId` | `[]` |
| `VideoMixerMosaicAddPort` | `i sessionId, i mixerId, i mosaicId, i portId` | `[]` |
| `VideoMixerMosaicRemovePort` | `i sessionId, i mixerId, i mosaicId, i portId` | `[]` |

- `codec` = `VideoCodec::Type`, `comp` = `Mosaic::Type`, `size` = code de taille
  (§4).
- `bitrate` en bits/s, `fps` en images/s, `intraPeriod` en nombre d'images entre
  deux images clés.
- `VideoMixerMosaicSetSlot` : `num` = index du slot dans la mosaïque, `portId` =
  port vidéo à y afficher (ou valeur de « verrouillage »/vide selon convention).
- `VideoMixerMosaicSetOverlayPNG` : `overlayPath` = chemin serveur d'un PNG.

### 6.10 Audio transcoders

| Méthode | Paramètres | `returnVal` |
|---------|-----------|-------------|
| `AudioTranscoderCreate` | `i sessionId, s name` | `[ int transcoderId ]` |
| `AudioTranscoderDelete` | `i sessionId, i transcoderId` | `[]` |
| `AudioTranscoderSetCodec` | `i sessionId, i transcoderId, i codec, S properties` | `[]` |
| `AudioTranscoderAttachToEndpoint` | `i sessionId, i transcoderId, i endpointId` | `[]` |
| `AudioTranscoderDettach` | `i sessionId, i transcoderId` | `[]` |

`codec` = `AudioCodec::Type`. `properties` = struct clé→valeur (chaînes).
`AudioTranscoderAttachToEndpoint` attache le transcodeur sur le flux **audio**
de l'endpoint.

### 6.11 Video transcoders

| Méthode | Paramètres | `returnVal` |
|---------|-----------|-------------|
| `VideoTranscoderCreate` | `i sessionId, s name` | `[ int videoTranscoderId ]` |
| `VideoTranscoderDelete` | `i sessionId, i videoTranscoderId` | `[]` |
| `VideoTranscoderSetCodec` | `i sessionId, i videoTranscoderId, i codec, i size, i fps, i bitrate, i intraPeriod, S properties` | `[]` |
| `VideoTranscoderFPU` | `i sessionId, i videoTranscoderId` | `[]` |
| `VideoTranscoderAttachToEndpoint` | `i sessionId, i videoTranscoderId, i endpointId` | `[]` |
| `VideoTranscoderDettach` | `i sessionId, i videoTranscoderId` | `[]` |

`VideoTranscoderFPU` = Fast Picture Update (force une image clé), typiquement en
réponse à un `ExternalFIRRequestedEvent`.

`fps` et `intraPeriod` sont des **bornes**, pas des garanties. Un transcodeur
n'invente pas d'image : il encode ce que sa source lui donne. Si la source est
plus lente que `fps`, le transcodeur mesure sa cadence réelle et **rouvre son
encodeur à cette cadence** — sans quoi le budget par image serait calculé pour
`fps` et le débit réel tomberait d'autant. Il met alors `intraPeriod` à la même
échelle, de sorte que la durée `intraPeriod / fps` **en secondes** reste celle
que le contrôleur a demandée. Aucun paramètre ne change : le contrôleur continue
d'exprimer `intraPeriod` en nombre d'images pour la cadence `fps` qu'il négocie.

Une pause de la source (mute vidéo) n'est jamais lue comme une cadence : rien ne
sort tant que rien n'entre, et l'encodeur garde la cadence d'avant la pause.

### 6.12 Connexions média génériques (WebRTC / ICE / data channel)

| Méthode | Paramètres | `returnVal` |
|---------|-----------|-------------|
| `GetMediaCandidates` | `i sessionId, i endpointId, i protocol, i media [, i role]` | `[ string url ]` |
| `ConfigureMediaConnection` | `i sessionId, i endpointId, i media, i role, i protocol, s token, s expectedPayload` | `[]` |
| `ConnectMediaConnection` | `i sessionId, i endpointId, i media, i role, s url` | `[]` |
| `SetupDataChannel` | `i sessionId, i endpointId, i media, i remoteSctpPort` | `[ int localSctpPort, int maxMessageSize, int streamId ]` |

- `protocol` = `MediaFrame::MediaProtocol`, `media` = `MediaFrame::Type`,
  `role` = `MediaFrame::MediaRole` (§4).
- `GetMediaCandidates` renvoie une chaîne `"<proto>://<ip>:<port>"` (candidat local)
  pour le transport et le **média** donnés. Le **port est le port de réception réel
  de ce média** : `GetMediaCandidates` et `EndpointStartReceiving` renvoient la même
  valeur (tous deux issus de `Port::GetLocalMediaPort()` → `RTPSession::GetLocalPort()`
  = `simPort`, alloué dès `EndpointCreate`). Le contrôleur peut donc utiliser ce port
  tel quel — inutile de substituer celui de `EndpointStartReceiving`. La garantie vaut
  aussi **avant** `StartReceiving` (le port est déjà attribué à la création de
  l'endpoint). `url` vaut sans port (`"<proto>://<ip>"`) uniquement si le port n'est
  pas encore attribué (`0`).
- L'**`ip`** est l'**adresse annoncée du profil d'adressage de la jambe** (§6.7 bis) —
  à défaut de profil demandé, celle du profil par défaut. Un
  `Port::GetLocalMediaHost()` non nul (transports WebSocket) reste prioritaire sur
  cette adresse. La même valeur est renvoyée par le `StartReceiving` de l'API MCU
  (`MCU-API.md` §4), de sorte que les deux API annoncent nécessairement la même
  adresse. Le serveur refuse de démarrer si aucune adresse n'est déterminable, donc
  `url` ne peut pas être `NULL` faute d'adresse — seulement faute de
  média/protocole. Côté exploitation (NAT, réseau interne, ports) :
  `NETWORK-CONFIGURATION.md`.
- `ConfigureMediaConnection` : `token` d'association de la connexion,
  `expectedPayload` = payload attendu. Il décide de la **nature du port**, donc
  il doit précéder `EndpointStartReceiving`. Un `protocol = 2` (WS) exige un
  `token` non vide : c'est lui que le navigateur présentera dans l'URL.
- **L'URL qu'ouvre le navigateur** (transport WS) est
  `ws://<host>:9090/jsr309/<sessionId>/<token>`, `wss://` si le serveur écoute
  en TLS (`[websocket] secure = true`). `GetMediaCandidates` en rend l'**origine**
  (`<schéma>://<host>:<port>`, et il rend bien `wss` quand le serveur est en
  TLS) ; le chemin `/jsr309/<sessionId>/<token>` est au contrôleur. Session
  inconnue ou token inconnu : **404**. URL sans `sessionId` ni token : **400**.
- **`SetupDataChannel`** — les paramètres SCTP d'une jambe texte sur data
  channel (`protocol = 5`). Le contrôleur donne le `a=sctp-port` du pair et
  repart avec les siens, qu'il publie dans son SDP :
  - `remoteSctpPort` = **0 quand le pair n'en a pas encore publié**, donc quand
    le contrôleur construit une **offre**. Le port vaut alors 5000, et le
    serveur **crée lui-même le canal** `t140` dès que l'association est montée :
    c'est le rôle de l'offrant (RFC 8865 §5), et un client qui répond attend ce
    canal. Avec une valeur non nulle, le serveur répond et attend celui du pair ;
  - `localSctpPort` → `a=sctp-port` de l'offre ou de la réponse ;
  - `maxMessageSize` → `a=max-message-size` ;
  - `streamId` vaut **-1 tant que le canal n'est pas ouvert** ; il ne sert qu'à
    un `a=dcmap` (RFC 8864) et peut être ignoré.

  À appeler **après** `ConfigureMediaConnection` avec `protocol = 5`, et avant
  de publier le SDP. La suite est la séquence habituelle d'une jambe chiffrée
  (fingerprint DTLS, credentials STUN, `StartReceiving`, `StartSending`) : une
  jambe data channel reste ICE + DTLS + UDP. Ces deux valeurs sont des
  propriétés du serveur — les recopier dans la configuration du contrôleur, ce
  serait la même faute que recopier une liste de codecs (§4).

#### `ConnectMediaConnection` — la jambe texte sortante

Le mediaserver **joue le navigateur** : au lieu d'attendre une connexion sur son
serveur WebSocket, il se connecte lui-même à `url`. C'est la réponse au pair qui
n'ouvre jamais de connexion vers nous — une passerelle, un service tiers.

- **Le texte seul.** `media` doit valoir `Text` (2). Tout autre média est
  refusé : l'audio et la vidéo restent en RTP.
- **`url`** est `ws://…` ou `wss://…`, chemin et requête compris. Le jeton, s'il
  y en a un, appartient à l'URL du pair. Le serveur n'en enregistre aucun de son
  côté : personne n'entrera par **notre** serveur pour cette jambe.
- Elle **bascule le port en WS elle-même**. Ne pas appeler
  `ConfigureMediaConnection` avant : celle-ci exigerait un token sans objet ici.
- **Le succès est asynchrone.** Il dit que la jambe est **armée**, pas qu'elle
  est ouverte. Seule une URL inutilisable — schéma inconnu, hôte absent, URL
  illisible — est une faute immédiate, parce qu'elle ne se réparera pas en
  attendant.
- **La reprise est indéfinie** : une tentative toutes les 5 s tant que la jambe
  vit. Un 401 ou un 403 est retenté comme le reste. Seule la fin de la jambe
  l'arrête (`EndpointDelete`, `MediaSessionDelete`).
- **Le contrôleur suit l'état par la file d'événements** :
  `EndpointConnectedEvent` (7) à chaque ouverture, `EndpointDisconnectedEvent`
  (6) à chaque perte d'une connexion établie (§5). Une **tentative**
  infructueuse ne publie rien : elle inonderait la file pour un pair qui
  n'écoute pas.
- Chaque coupure est une **perte annoncée** (T.140 §5.3) : un U+FFFD part vers
  le pair RTP quand la connexion tombe, et vers le pair WebSocket à la
  reconnexion. Le texte reçu pendant la coupure est **perdu**, jamais rejoué.
- **`GetMediaCandidates` rend l'URL distante** pour cette jambe. Une jambe
  cliente n'a pas d'écoute locale : publier celle du serveur serait publier une
  adresse où personne n'entrera.
- **Prérequis serveur** : le serveur WebSocket doit tourner
  (`[websocket] port`), même si aucune connexion entrante n'est attendue — c'est
  son réacteur qui pilote les jambes sortantes. En `wss://`, le certificat du
  pair est vérifié contre le magasin du système ; `[websocket.client] ca` ajoute
  une autorité, `[websocket.client] verify = false` désactive la vérification
  (`README.md`).

### 6.13 SpeechProcessor (voix et texte entre deux jambes)

Un `SpeechProcessor` relie **deux ports**, `0` (A) et `1` (B), chacun branché
sur un endpoint, pour l'**audio** et le **texte** seulement. Il sert à la
transcription d'un appel (une jambe de chaque côté) et au chatbot (une seule
jambe, sur le port 0). Conception : `docs/conception/SPEECH-PROCESSOR/SPEC.md`.

| Méthode | Paramètres | `returnVal` |
|---------|-----------|-------------|
| `SpeechProcessorCreate` | `i sessionId, s name` | `[ int spId ]` |
| `SpeechProcessorDelete` | `i sessionId, i spId` | `[]` |
| `SpeechProcessorPortSetCodec` | `i sessionId, i spId, i port, i codec` | `[]` |
| `SpeechProcessorSetComfortNoise` | `i sessionId, i spId, i port, i dbov` | `[]` |
| `SpeechProcessorAttachToEndpoint` | `i sessionId, i spId, i port, i endpointId, i media` | `[]` |
| `EndpointAttachToSpeechProcessor` | `i sessionId, i endpointId, i spId, i port, i media` | `[]` |
| `SpeechProcessorDettach` | `i sessionId, i spId, i port, i media` | `[]` |
| `SpeechProcessorStartRecognition` | `i sessionId, i spId, i port, b toEvents, i textPort, b halfDuplex` | `[]` |
| `SpeechProcessorStopRecognition` | `i sessionId, i spId, i port` | `[]` |
| `SpeechProcessorStartSynthesis` | `i sessionId, i spId, i port, i textSourcePort, s voice, b announceCorrections` | `[]` |
| `SpeechProcessorStopSynthesis` | `i sessionId, i spId, i port` | `[]` |
| `SpeechProcessorSay` | `i sessionId, i spId, i port, s text` | `[ int sayId ]` |
| `SpeechProcessorStopSpeaking` | `i sessionId, i spId, i port` | `[]` |

- `port` = `0` (A) ou `1` (B). `media` = `Audio` (0) ou `Text` (2), §4.
  `codec` = `AudioCodec::Type`. Même convention que le reste de l'API :
  `XAttachToY` veut dire que **X reçoit de Y**. Un port se branche donc par
  deux appels et par média : `SpeechProcessorAttachToEndpoint` (le port reçoit
  de l'endpoint) et `EndpointAttachToSpeechProcessor` (l'endpoint reçoit du
  port).
- **Chaque média est facultatif** sur un port : une jambe texte seule d'un côté
  et une jambe audio seule de l'autre est un montage valide.
- **La vidéo ne passe pas par le SpeechProcessor.** Elle va d'un endpoint à
  l'autre par `EndpointAttachToEndpoint`, ce qui garde les FPU, REMB et RPSI de
  bout en bout.
- **Les relais sont automatiques.** Dès qu'un média entre sur un port et que la
  sortie du même média est branchée sur l'autre, il passe. Aucun appel ne les
  active.
- **L'audio est toujours décodé, mixé, puis réencodé** au codec du port. Il
  faut donc un `SpeechProcessorPortSetCodec` par port qui émet de l'audio,
  d'après le SDP de sa jambe ; sans lui, le port n'émet rien. Une jambe PCMA et
  une jambe Opus se parlent ainsi sans transcodeur. Le flux sortant garde un
  SSRC et des timestamps continus. Le mix interne est à 16 kHz : un relais
  Opus ↔ Opus perd la bande au-delà de 8 kHz. Latence ajoutée : 40 à 80 ms.
- **Le bruit de confort.** Le port émet sans interruption, et mêle à l'audio un
  bruit blanc léger (-65 dBov par défaut). Un silence numérique pur ressemble à
  une ligne coupée, et un pair sans DTX finit par déclarer le flux mort.
  `SpeechProcessorSetComfortNoise` le règle par port, de -96 à 0 dBov ; `0`
  donne un silence exact.
- **Le codec du texte sortant** n'est pas à poser : le port émet du T.140 RED
  (RFC 4103) si l'endpoint attaché l'accepte dans sa `rtpMap` de sortie, du
  T.140 nu sinon. Le texte entrant peut être de l'un ou de l'autre. Il part par
  paquets espacés de 300 ms au plus.
- **La reconnaissance vocale** (`SpeechProcessorStartRecognition`) transcrit
  la voix qui entre sur `port`. Le texte va aux événements (`toEvents`, type 8)
  et/ou en T.140 sur la sortie texte de `textPort` (`-1` : aucune). Il faut au
  moins une des deux destinations. En chatbot, `textPort` est le port de la
  voix : l'utilisateur lit ce qu'il a dit. En transcription, c'est l'autre
  port. Sur une sortie texte, la transcription et le texte relayé ne se
  mélangent jamais au milieu d'une ligne : chaque énoncé reconnu se termine
  par un saut de ligne (U+2028). Rappeler la méthode remplace le réglage du
  port et rouvre le flux. `SpeechProcessorStopRecognition` arrête : le texte
  d'un énoncé pas encore clos est perdu.
- `halfDuplex` coupe la reconnaissance du port tant que la synthèse lui
  parle. C'est un secours contre l'écho : un téléphone en mains libres
  renverrait la synthèse, qui serait transcrite.
- **La synthèse vocale** (`SpeechProcessorStartSynthesis`) parle dans l'audio
  qui sort de `port`, mélangée au relais et au bruit de confort. Elle dit :
  - les `SpeechProcessorSay` du contrôleur, dans l'ordre d'arrivée. `Say` rend
    tout de suite un `sayId`, que portent les événements 9 et 10 ;
  - la frappe de `textSourcePort` (`-1` : le contrôleur seul), au fil de la
    frappe. Une phrase part dès qu'un `.`, `?`, `!`, `:` ou `…` est tapé, sur une
    fin de ligne, ou sur un blanc quand plus de cinq mots attendent. Jamais
    sur un silence de frappe : un mot n'est pas coupé en deux. « 3.5 » ou
    « 10:30 » sont donc dits en deux morceaux.
- `voice` est un **alias** de la configuration de speech-server (vide : la
  voix par défaut de la langue), jamais un `voice_id` Mistral. La liste se
  demande à speech-server (`GET /control/voices`) : ne pas la recopier côté
  contrôleur.
- **Les corrections.** Un retour arrière qui remonte dans du texte déjà dit
  coupe la synthèse (comme `StopSpeaking`) et dit tout de suite
  « Correction » si `announceCorrections` est vrai. La phrase touchée, depuis
  la ponctuation qui la précède, est redite quand la ligne n'a pas
  changé depuis 2 s, ou tout de suite en fin de ligne. Les phrases intactes
  de la ligne ne sont pas redites. Exemple : « deux pizas. », puis six
  retours arrière et « pizzas pour ce soir. » donnent « Correction », puis
  « deux pizzas pour ce soir. ».
- `SpeechProcessorStopSpeaking` coupe tout de suite ce qui est dit et ce qui
  attend. Chaque `Say` pas fini reçoit son événement 10 avec
  `interrupted = true`. C'est l'outil du barge-in.
- `SpeechProcessorStopSynthesis` ferme le flux : les `Say` en cours s'arrêtent
  sans événement 10.
- La reconnaissance et la synthèse exigent que le serveur connaisse
  speech-server (`[speech] url`, `streaming_url`). Le bloc `speech` de
  `/status/general` dit si c'est le cas.

> **Ce qui se paie.** Mistral facture les secondes d'audio reçues. Le
> SpeechProcessor n'envoie que la parole : une VAD met le flux en pause après
> 700 ms de silence, et le reprend avec les 300 ms qui précèdent la parole,
> pour ne pas couper la première syllabe. Une parole n'est déclarée qu'après
> 250 ms de voix : un bruit bref n'est pas envoyé. Il ouvre une session `asr` par port
> source. La synthèse est facturée au caractère : une session `tts` par port
> destination, et une phrase dite deux fois (correction) est payée deux fois.
> `[speech] account` nomme le compte qui reçoit les compteurs de
> speech-server : un compte par client permet de ventiler le coût.

Erreurs propres (`returnCode` 0, `errorMsg`) :

| Cas | `errorMsg` |
|-----|-----------|
| `port` hors de {0, 1} | `SpeechProcessor port must be 0 (A) or 1 (B)` |
| `media` = Video | `SpeechProcessor carries audio and text only: attach video endpoint to endpoint` |
| `dbov` hors de [-96, 0] | `Comfort noise level must be between -96 and 0 dBov (0 = silence)` |
| `textPort` hors de {-1, 0, 1} | `SpeechProcessor textPort must be 0 (A), 1 (B) or -1 (none)` |
| `toEvents` faux et `textPort` = -1 | `Recognized text must go somewhere: toEvents, textPort or both` |
| `textSourcePort` hors de {-1, 0, 1} | `SpeechProcessor textSourcePort must be 0 (A), 1 (B) or -1 (controller only)` |
| `Say` ou `StopSpeaking` sans synthèse active sur le port | `speech synthesis not active on this port` |
| `Say` d'un texte vide ou blanc | `Nothing to say` |
| serveur lancé sans `[speech] url` | `speech service not configured` |
| endpoint sans le média demandé, `spId` ou `endpointId` inconnu | message générique de la méthode |

---

## 7. Format des statistiques (`EndpointGetStatistics`)

`returnVal` est un **tableau** : un tuple par média actif de l'endpoint. Chaque
tuple a la forme (`(siiiiiiiiiii)`, réf. `xmlserialize()` dans
`mcu/src/xmlhandler.cpp`) :

| Pos | Type | Champ |
|-----|------|-------|
| 0 | string | media (nom du média : `"audio"`, `"video"`, `"text"`) |
| 1 | int | isReceiving (0/1) |
| 2 | int | isSending (0/1) |
| 3 | int | lostRecvPackets |
| 4 | int | numRecvPackets |
| 5 | int | numSendPackets |
| 6 | int | totalRecvBytes |
| 7 | int | totalSendBytes |
| 8 | int | bwOut (bande passante sortante) |
| 9 | int | bwIn (bande passante entrante) |
| 10 | int | sendingCodec (code codec) |
| 11 | int | receivingCodec (code codec) |

---

## 8. Notes pour l'intégration du contrôleur SIP

- **Enveloppe** : toujours vérifier `returnCode == 1` avant d'exploiter
  `returnVal` ; sinon lire `errorMsg`.
- **File d'événements** : prévoir un process/tâche dédié qui maintient le GET
  *chunked* sur `/events/jsr309/<queueId>` ouvert et décode chaque
  `<methodResponse>` reçu ; gérer le keep-alive `\r\n` (pas un événement).
- **Encodage** : envoyer les chaînes en UTF-8.
- **rtpMap / properties** : ce sont des `struct` XML-RPC ; en Elixir, une map
  `%{ "clé" => valeur }`. Attention : dans `rtpMap`, la **clé est le payload
  type** (string) et la **valeur le code codec** (integer).
- **Ordre des paramètres** : respecter strictement l'ordre du tableau ci-dessus
  (l'API ne nomme pas les paramètres, c'est du positionnel).
- **Négatif = échec** : à la création, un id < 0 (ou `returnCode 0`) indique un
  échec — ne pas le stocker.
- **Reconnaissance vocale** (§6.13) : sans `[speech] url`, seuls les relais
  d'un SpeechProcessor fonctionnent ; lire le bloc `speech` de
  `/status/general` avant d'en dépendre. Une panne de speech-server ne coupe
  jamais l'appel : elle arrive en `SpeechServiceEvent` (12), et le serveur
  reprend seul. Le barge-in est l'affaire du contrôleur : le serveur publie
  `SpeechActivityEvent` (11), il ne coupe rien de lui-même ; le contrôleur
  appelle `SpeechProcessorStopSpeaking` s'il veut couper la synthèse.
- **Voix** : les alias se demandent à speech-server (`GET /control/voices`).

---

## 9. Call flows détaillés (SDP offer/answer ↔ RPC)

Le media server **ne parle pas SIP** : c'est le contrôleur SIP qui gère la
signalisation et le SDP. Le serveur ne connaît que ses commandes XML-RPC. Cette
section décrit la correspondance exacte entre le SDP offer/answer et les appels
RPC, dans l'ordre, pour un appel **entrant** puis **sortant**.

Toutes les opérations média sont **par `media`** (`0`=audio, `1`=video,
`2`=text) : pour un appel audio+vidéo, répéter les étapes média pour chaque
`media` présent dans le SDP. On note `EP` = `endpointId`, `S` = `sessionId`.

### 9.0 Correspondance SDP ↔ RPC

| Élément SDP | Sens | RPC |
|-------------|------|-----|
| `m=<media> <port> …` **local** (le nôtre) | ← | `port` = retour de `EndpointStartReceiving` |
| `c=`/candidat `host` **local** | ← | `GetMediaCandidates(RTP, media)` → `rtp://ip:port` |
| payload types **locaux** (ce qu'on accepte) | ← | **clés** de `returnVal[1]` de `EndpointStartReceiving` (proposés via `rtpMap`, PT non supportés **filtrés** du retour) |
| `a=fmtp:<pt>` **local** (nos paramètres) | ← | `returnVal[1]` de `EndpointStartReceiving` (`{ "<pt>":"<params>" }`, valeur `""` = codec accepté **sans** `a=fmtp`) |
| paramètres codec **locaux** à imposer (ex. `h264.profile-level-id`) | → | `EndpointSetRTPProperties(codec.<x>.<param>)` **avant** `EndpointStartReceiving` |
| `a=crypto` **local** (SRTP-SDES) | ↔ | clé fournie à `EndpointSetLocalCryptoSDES` = celle publiée dans notre SDP |
| `a=fingerprint`/`a=setup` **local** (DTLS) | ← | `EndpointGetLocalCryptoDTLSFingerprint(hash)` |
| `a=ice-ufrag`/`a=ice-pwd` **local** | ↔ | credentials fournis à `EndpointSetLocalSTUNCredentials` = ceux publiés |
| `m=`/`c=` **distant** (ip:port) | → | `EndpointStartSending(media, ip, port, rtpMap)` |
| payload types **distants** (ce qu'on envoie) | → | `rtpMap` de `EndpointStartSending` |
| `a=crypto` **distant** (SRTP-SDES) | → | `EndpointSetRemoteCryptoSDES(suite, key)` |
| `a=setup`/`a=fingerprint` **distant** (DTLS) | → | `EndpointSetRemoteCryptoDTLS(setup, hash, fingerprint)` |
| `a=ice-ufrag`/`a=ice-pwd` **distant** | → | `EndpointSetRemoteSTUNCredentials(user, pwd)` |
| `a=rtcp-mux`, ssrc, extensions… **distant** | → | `EndpointSetRTPProperties(properties)` |
| candidats trickle **distants** (post-SDP) | → | `EndpointAddICECandidate(candidate)` |

> Une seule pile de sécurité par média selon le SDP : **SDES** (SRTP par clé
> dans le SDP), **DTLS-SRTP** (fingerprint + handshake), ou **rien** (RTP clair).
> Poser les credentials/clefs **avant** de démarrer le média (émission/réception)
> pour qu'aucun paquet ne circule avant l'établissement des clés.

### 9.1 Appel entrant — media server = UAS (on reçoit l'offre, on renvoie la réponse)

```
Pair (offre) ──INVITE+SDP──▶ contrôleur SIP ──XML-RPC──▶ mediaserver
                             contrôleur SIP ◀─200 OK+SDP── (réponse construite ici)
```

Une seule fois (réutilisable entre appels) : `EventQueueCreate` → `queueId,
sourceName` + ouvrir le long-poll sur `sourceName`.

Par appel :

1. `MediaSessionCreate(tag, queueId)` → `S`
2. `EndpointCreate(S, name, audio, video, text)` → `EP`
   (flags = médias présents dans l'offre)

Pour **chaque média** de l'offre :

3. `EndpointSetRTPProperties(S, EP, media, {rtcp-mux, …})` — attributs de l'offre
4. Sécurité **distante** (depuis l'offre), selon le cas :
   - SDES : `EndpointSetRemoteCryptoSDES(S, EP, media, suite, key)`
   - DTLS : `EndpointSetRemoteCryptoDTLS(S, EP, media, setup, hash, fingerprint)`
   - ICE : `EndpointSetRemoteSTUNCredentials(S, EP, media, ufrag, pwd)`
5. Sécurité **locale** (pour la réponse) :
   - SDES : `EndpointSetLocalCryptoSDES(S, EP, media, suite, key)` (clé qu'on
     publiera)
   - DTLS : `EndpointGetLocalCryptoDTLSFingerprint(hash)` → fingerprint pour notre SDP
   - ICE : `EndpointSetLocalSTUNCredentials(S, EP, media, ufrag, pwd)` (à publier)
6. `EndpointStartReceiving(S, EP, media, rtpMap)` → `[recvPort, fmtpByPt]`.
   `rtpMap` = les PT de l'offre qu'on veut accepter ; `fmtpByPt` (`returnVal[1]`)
   liste **chaque PT réellement accepté** (clé présente, valeur `""` si le codec
   n'a pas de `fmtp`) et **omet les PT filtrés** — c'est la liste autoritative des
   PT retenus, avec leurs paramètres `a=fmtp` (§6.7).
7. `GetMediaCandidates(S, EP, RTP=0, media)` → `rtp://ip:port` (adresse locale)
8. `EndpointStartSending(S, EP, media, remoteIp, remotePort, rtpMap)`
   (ip/port pris dans l'offre)

Puis :

9. **Router le média** (selon le scénario) : pont vers l'autre patte
   (`EndpointAttachToEndpoint`), mixers (`…AttachToAudioMixerPort` /
   `…VideoMixerPort`), player, transcoder… (cf. §9.3).
10. **Construire et envoyer le 200 OK** : `recvPort` (étape 6) + candidat local
    (étape 7) + crypto locale (étape 5). Les **payload types de la m-line** =
    les **clés** de `fmtpByPt` (étape 6) ; pour chaque clé de valeur non vide,
    ajouter une ligne `a=fmtp:<pt> <valeur>` (une clé à valeur `""` = codec
    accepté sans `a=fmtp`).
11. `EndpointStartRTPTimeout(S, EP, media, timeoutMs)` — **après** l'envoi du
    200 OK, pour armer le watchdog (voir §6.7).
12. Trickle : à chaque candidat distant reçu ensuite,
    `EndpointAddICECandidate(S, EP, media, candidate)`.

> Étapes 3-8 : l'ordre entre « sécurité » et « start » compte (clés avant média).
> `EndpointStartSending` peut être appelé avant l'envoi du 200 OK (l'offre porte
> déjà l'adresse distante) — **mais l'armement (étape 11) doit venir après**.

### 9.2 Appel sortant — media server = UAC (on génère l'offre, on reçoit la réponse)

```
contrôleur SIP ──INVITE+SDP(offre)──▶ Pair
contrôleur SIP ◀──200 OK+SDP(réponse)── Pair
contrôleur SIP ──ACK──▶ Pair
```

Une seule fois : `EventQueueCreate` + long-poll (comme §9.1).

Construction de l'**offre** :

1. `MediaSessionCreate(tag, queueId)` → `S`
2. `EndpointCreate(S, name, audio, video, text)` → `EP`

Pour **chaque média** offert :

3. Sécurité **locale** (pour l'offre) :
   - SDES : `EndpointSetLocalCryptoSDES(S, EP, media, suite, key)`
   - DTLS : `EndpointGetLocalCryptoDTLSFingerprint(hash)`
   - ICE : `EndpointSetLocalSTUNCredentials(S, EP, media, ufrag, pwd)`
4. `EndpointStartReceiving(S, EP, media, rtpMap)` → `[recvPort, fmtpByPt]`.
   `fmtpByPt` (`returnVal[1]`) liste **chaque PT accepté** (clé présente, valeur
   `""` si sans `fmtp`) et exprime nos **capacités brutes** (config + défauts) ;
   la contrainte du pair n'arrive qu'à l'étape 7 (voir phase 5).
5. `GetMediaCandidates(S, EP, RTP=0, media)` → adresse locale
6. **Construire et envoyer l'INVITE** avec l'offre (recvPort + candidat + crypto
   locale). Les **payload types de la m-line offerte** = les **clés** de
   `fmtpByPt` ; pour chaque clé de valeur non vide, une ligne
   `a=fmtp:<pt> <valeur>` (une clé à valeur `""` = codec offert sans `a=fmtp`).

À réception du **200 OK** (réponse du pair) :

7. `EndpointSetRTPProperties(S, EP, media, {rtcp-mux, …})` — attributs de la réponse
8. Sécurité **distante** (depuis la réponse) : `EndpointSetRemoteCryptoSDES` /
   `…RemoteCryptoDTLS` / `…RemoteSTUNCredentials` selon le cas
9. `EndpointStartSending(S, EP, media, remoteIp, remotePort, rtpMap)`
   (ip/port de la réponse ; `rtpMap` = codecs réellement retenus)
10. **Envoyer l'ACK**.
11. Router le média (§9.3).
12. `EndpointStartRTPTimeout(S, EP, media, timeoutMs)` — **après** traitement de
    la réponse / envoi de l'ACK.
13. Trickle : `EndpointAddICECandidate(...)` pour les candidats reçus ensuite.

### 9.3 Routage du média — pont B2B et conférence

**Pont entre deux pattes** (`A` et `B`, deux endpoints de la même session) —
attacher **dans les deux sens et pour chaque média** :

```
EndpointAttachToEndpoint(S, A, B, AUDIO)   // média audio de B → A
EndpointAttachToEndpoint(S, B, A, AUDIO)   // média audio de A → B
EndpointAttachToEndpoint(S, A, B, VIDEO)   // idem vidéo
EndpointAttachToEndpoint(S, B, A, VIDEO)
```

> `EndpointAttachToEndpoint(S, endpointId, sourceId, media)` route le média de
> **`sourceId` vers `endpointId`**. Un pont bidirectionnel = deux appels.

**Conférence** (mélange) : créer les mixers une fois
(`AudioMixerCreate`/`VideoMixerCreate`), puis par participant un port
(`AudioMixerPortCreate`/`VideoMixerPortCreate`) attaché à l'endpoint
(`AudioMixerPortAttachToEndpoint` / `VideoMixerPortAttachToEndpoint`). La
composition vidéo passe par une mosaïque (`VideoMixerMosaic*`, §6.9).

### 9.4 Renégociation (re-INVITE) et mise en attente

- **Mise en attente** (`sendonly`/`recvonly`, le média entrant s'arrête
  légitimement) : **désarmer** le watchdog par
  `EndpointStartRTPTimeout(S, EP, media, 0)` pour éviter un faux
  `EndpointDisconnectedEvent`. À la reprise, ré-armer avec `timeoutMs > 0`.
- **Changement d'adresse/codec distant** : `EndpointStopSending(S, EP, media)`
  puis `EndpointStartSending(...)` avec la nouvelle adresse / le nouveau `rtpMap`.
- **Nouveaux candidats** (trickle) : `EndpointAddICECandidate(...)`.

### 9.5 Terminaison

Par média puis par objet, dans l'ordre :

```
EndpointStopSending(S, EP, media)          // par média
EndpointStopReceiving(S, EP, media)
EndpointDettach(S, EP, media)              // si attaché
EndpointDelete(S, EP)
MediaSessionDelete(S)
EventQueueDelete(queueId)                  // si la file n'est plus réutilisée
```

Le `MediaSessionDelete` libère en cascade les objets restants de la session ;
détruire proprement les endpoints d'abord reste préférable.

### 9.6 Points de vigilance pour le contrôleur

- **Armement du watchdog** : toujours **après** l'émission du answer (entrant) ou
  le traitement du answer + ACK (sortant). Jamais pendant la sonnerie. Désarmer
  sur hold. Traiter `EndpointDisconnectedEvent` (type 6) comme une perte de
  média (raccrocher / réémettre selon la politique).
- **`sessionTag`** : le `tag` passé à `MediaSessionCreate` est renvoyé tel quel
  dans chaque événement — l'utiliser pour router l'événement vers le bon appel.
- **`playerTag`/`recorderTag`** : de même, ce sont les `name` passés à la
  création ; les events de cycle de vie (1, 3, 4, 5) les portent.
- **rtpMap asymétrique** : le `rtpMap` de `StartReceiving` (ce qu'on accepte) et
  celui de `StartSending` (ce qu'on émet) peuvent différer selon la négociation.
- **Idempotence / erreurs** : vérifier `returnCode == 1` après **chaque** appel ;
  en cas d'échec en cours de montage, dérouler la terminaison (§9.5) pour ne pas
  fuiter de session/endpoint côté serveur.
- **Long-poll permanent** : tant qu'un appel vit, sa file d'événements doit être
  lue. 60 s sans lecteur et le serveur détruit la file **et les sessions
  associées** (§5) — c'est le filet contre les sessions orphelines, mais c'est
  aussi ce qui punit un contrôleur qui laisserait tomber son long-poll en
  gardant ses appels. Reconnexion immédiate en cas de coupure.

### 9.7 Négociation des codecs et des `fmtp` (dynamique cible)

> 🔷 Le **filtrage des codecs** et la **production du `fmtp` local** (sens
> réception) sont **livrés** (phases 1-4 de `nego_fmtp.md`) : `EndpointStartReceiving`
> renvoie `[recvPort, fmtpByPt]` (§6.7). Reste en cours (phase 5) la
> **négociation entrante** : parsing de la clé `codec.<x>.fmtp` reçue du pair pour
> **contraindre l'émission**. Un contrôleur tolérant teste la présence de
> `returnVal[1]`.

**Principe.** Le média serveur devient l'autorité sur les codecs : il **filtre**
la `rtpMap` proposée par ses codecs réellement supportés et **produit les
paramètres `fmtp`** du SDP local. Le contrôleur SIP n'a plus à coder en dur
`profile-level-id`, `sprop-parameter-sets`, `useinbandfec`, etc.

**Rappel de sémantique SDP.** Un SDP décrit la capacité **en réception** de celui
qui l'émet. L'offer (INVITE) = ce que le distant sait **décoder** ; l'answer
(200 OK) = ce que **nous** savons décoder. L'answer est un **sous-ensemble** de
l'offer (RFC 3264) : l'offer sert donc de **menu** dans lequel on pioche notre
propre réception, en réutilisant les **numéros de PT de l'offer**. Le `fmtp` de
l'offer (capacité de décodage du distant) contraint surtout **notre émission** ;
notre `fmtp` d'answer reste l'expression de **notre** capacité de décodage.

**Appel entrant (UAS — on reçoit l'INVITE, on construit l'answer).** Le `fmtp`
distant est connu dès l'offer → le pousser **avant** `StartReceiving` :

```
Par média de l'offre :
1. EndpointSetRTPProperties(S, EP, media, { "codec.<x>.fmtp": "<fmtp de l'offre>", … })
2. EndpointStartReceiving(S, EP, media, rtpMap_offre)
     → returnVal = [ recvPort, { "<pt>": "<fmtp local>" } ]   # clés = PT acceptés
3. Construire l'answer : m-line = clés de returnVal[1] ; pour chaque valeur non vide,
   une ligne a=fmtp:<pt> <valeur> ("" = codec accepté sans a=fmtp) ; + recvPort,
   crypto/candidats locaux.
4. Envoyer le 200 OK.
5. EndpointStartSending(S, EP, media, remoteIp, remotePort, rtpMap_answer)
     → l'émission respecte d'emblée les contraintes du pair (étape 1).
6. EndpointStartRTPTimeout(...)   # après le 200 OK
```

**Appel sortant (UAC — on génère l'INVITE, on reçoit l'answer).** Aucun `fmtp`
distant à `StartReceiving` → l'ingestion vient **avant** `StartSending` :

```
Par média offert :
1. EndpointStartReceiving(S, EP, media, rtpMap_qu_on_veut_offrir)
     → returnVal = [ recvPort, { "<pt>": "<fmtp local = nos capacités>" } ]
       (clés = PT acceptés ; H.264 : sprop-parameter-sets best-effort / omis — pas encore encodé)
2. Construire et envoyer l'INVITE : m-line = clés de returnVal[1] ; pour chaque
   valeur non vide, une ligne a=fmtp:<pt> <valeur> ("" = offert sans a=fmtp).
À réception du 200 OK :
3. EndpointSetRTPProperties(S, EP, media, { "codec.<x>.fmtp": "<fmtp de l'answer>", … })
4. EndpointStartSending(S, EP, media, remoteIp, remotePort, rtpMap_answer)
     → l'encodeur est configuré selon le fmtp du pair (étape 3).
5. Envoyer l'ACK ; 6. EndpointStartRTPTimeout(...)
```

**Points de vigilance.**
- Le `rtpMap` d'entrée de `StartReceiving` est le **menu** ; le média serveur
  peut en retirer des PT (non supportés) → se fier à `returnVal[1]` pour la
  m-line, pas à ce qu'on a proposé.
- `codec.<x>.fmtp` et les propriétés transport (`rtcp-mux`, `ssrc`…) coexistent
  dans le même `EndpointSetRTPProperties` : le serveur route les clés `codec.*`
  vers la négociation et les autres vers le transport.
- Les paramètres `fmtp` renvoyés sont **sans** `a=fmtp:<pt> ` : le contrôleur SIP
  préfixe lui-même avec le PT (qu'il connaît déjà, clé de la struct).

### 9.8 Voix et texte par un SpeechProcessor

A est l'utilisateur sourd, sur un client SIP ; B est l'entendant. Les deux
jambes sont montées comme au §9.1 et au §9.2 (StartReceiving, StartSending,
sécurité) ; seul le routage diffère de celui du §9.3. Ces suites d'appels sont
jouées par `mcu/tests/test_speech_processor_xmlrpc.cpp`.

**Cas 3 et 4 — texte et voix des deux côtés, avec ou sans vidéo.** La voix et le
texte de chaque côté passent à l'autre.

```
SpeechProcessorCreate(S, "transcription")             → SP
SpeechProcessorPortSetCodec(S, SP, 0, codecAudioA)    // d'après le SDP de A
SpeechProcessorPortSetCodec(S, SP, 1, codecAudioB)    // d'après le SDP de B
// pour media = AUDIO, puis TEXT :
SpeechProcessorAttachToEndpoint(S, SP, 0, A, media)   // le port A reçoit de A
EndpointAttachToSpeechProcessor(S, A, SP, 0, media)   // A reçoit du port A
SpeechProcessorAttachToEndpoint(S, SP, 1, B, media)
EndpointAttachToSpeechProcessor(S, B, SP, 1, media)
// cas 3 seulement, la vidéo de bout en bout :
EndpointAttachToEndpoint(S, A, B, VIDEO)
EndpointAttachToEndpoint(S, B, A, VIDEO)
// facultatif :
SpeechProcessorSetComfortNoise(S, SP, 1, -60)
```

**Cas 2 — texte seul côté A, voix côté B.** Le port A ne porte que le texte, le
port B que l'audio.

```
SpeechProcessorCreate(S, "texte-voix")                → SP
SpeechProcessorAttachToEndpoint(S, SP, 0, A, TEXT)
EndpointAttachToSpeechProcessor(S, A, SP, 0, TEXT)
SpeechProcessorPortSetCodec(S, SP, 1, codecAudioB)
SpeechProcessorAttachToEndpoint(S, SP, 1, B, AUDIO)
EndpointAttachToSpeechProcessor(S, B, SP, 1, AUDIO)
```

Puis la synthèse du texte de A vers B, et la transcription de la voix de B
vers le texte de A :

```
SpeechProcessorStartSynthesis(S, SP, 1, 0, "", true)          // texte de A → voix vers B
SpeechProcessorStartRecognition(S, SP, 1, false, 0, false)   // voix de B → texte de A
```

Pour les cas 3 et 4, le texte de A est dit vers B, la voix de B est
transcrite vers le texte de A, et la voix de A, si le contrôleur le veut, vers
le texte de B :

```
SpeechProcessorStartSynthesis(S, SP, 1, 0, "", true)          // texte de A → voix vers B
SpeechProcessorStartRecognition(S, SP, 1, false, 0, false)   // voix de B → texte de A
SpeechProcessorStartRecognition(S, SP, 0, false, 1, false)   // facultatif
```

**Cas 1 — texte et voix côté A, voix côté B** : comme les cas 3 et 4, sans les
deux attaches TEXT du port B.

**Chatbot — une seule jambe, sur le port A.** La voix de l'utilisateur part
en événements ; `final = true` porte l'énoncé à donner au modèle de langage.
Sa transcription peut aussi revenir en texte à l'utilisateur, sur le même
port.

```
SpeechProcessorCreate(S, "chatbot")                   → SP
SpeechProcessorPortSetCodec(S, SP, 0, codecAudioA)
// pour media = AUDIO, et TEXT si la jambe en porte :
SpeechProcessorAttachToEndpoint(S, SP, 0, A, media)
EndpointAttachToSpeechProcessor(S, A, SP, 0, media)
SpeechProcessorStartRecognition(S, SP, 0, true, 0, false)    // ou textPort = -1
SpeechProcessorStartSynthesis(S, SP, 0, -1, "", false)        // le contrôleur parle
// événements : SpeechServiceEvent up (asr, puis tts), puis pour chaque énoncé
// SpeechActivityEvent true, SpeechRecognizedEvent final=false…,
// SpeechActivityEvent false, SpeechRecognizedEvent final=true
SpeechProcessorSay(S, SP, 0, "Bonjour, que puis-je faire ?") → sayId
// SpeechSynthesisStartedEvent sayId … SpeechSynthesisDoneEvent sayId
// barge-in : SpeechActivityEvent true pendant la synthèse →
SpeechProcessorStopSpeaking(S, SP, 0)                         // Done interrupted=true
```

**Terminaison.** Le SpeechProcessor avant les endpoints qu'il relie :

```
SpeechProcessorStopRecognition(S, SP, port)                   // facultatif
SpeechProcessorStopSynthesis(S, SP, port)                     // facultatif
EndpointDettach(S, A, AUDIO) ; EndpointDettach(S, A, TEXT)    // idem pour B
SpeechProcessorDelete(S, SP)
EndpointDelete(S, A) ; EndpointDelete(S, B)
MediaSessionDelete(S)
```

`MediaSessionDelete` emporte aussi un SpeechProcessor oublié.

---

*Source : `mcu/src/jsr309/xmlrpcjsr309.cpp` (table `jsr309CmdList`),
`mcu/src/xmlhandler.cpp`, `mcu/src/xmlstreaminghandler.cpp`,
`mcu/src/jsr309/*`. Codecs : `mcu/include/codecs.h`, `mcu/include/mosaic.h`,
`libmedikit/medkit/media.h`.*
