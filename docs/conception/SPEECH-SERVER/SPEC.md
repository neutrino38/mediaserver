# Serveur de traitement de la voix (`speech-server`)

> Statut : **réalisé**. Le serveur est livré dans le paquet
> `mediaserver-speech`. Le client côté mediaserver est conçu dans la
> [SPEC SpeechProcessor](../SPEECH-PROCESSOR/SPEC.md). La quatrième
> fonction, `pred`, a sa propre conception :
> [SPEC TEXT-PREDICTION](../TEXT-PREDICTION/SPEC.md).
> Ce qui reste ouvert est au §16.
>
> Décision d'architecture : le calcul de la voix est fait en ligne, par
> Mistral AI, sans moteur local
> ([ADR 005](../../architecture/adr-005-speech-server-mistral-en-ligne.md)).
> Le serveur est un binaire à part du mediaserver
> ([ADR 003](../../architecture/adr-003-tts-serveur-websocket.md)).
>
> Doc exploitant (installation, configuration, API) :
> [`docs/SPEECH-SERVER.md`](../../SPEECH-SERVER.md). Ce document-ci porte la
> conception. Les numéros de section sont cités par le code : ils ne
> changent pas.
>
> Vocabulaire. **ASR** (*automatic speech recognition*) : transformer la voix
> en texte. **TTS** (*text-to-speech*) : transformer le texte en voix.
> **COMP** : corriger un texte en cours de frappe. **T.140** : norme du texte
> temps réel, caractère par caractère, avec un caractère d'effacement
> (U+0008) et un séparateur de ligne (U+2028). **Jeton** : le droit d'ouvrir
> un flux, une seule fois. **Application** : le serveur web qui sert les
> pages aux utilisateurs et qui demande les jetons. **Client** : le
> navigateur, ou le mediaserver, qui ouvre le flux.

## 1. Objectif

Un binaire à part, `speech-server`, rend quatre services en flux :

| Fonction | Entrée | Sortie |
|---|---|---|
| `asr` | voix (PCM) | texte temps réel |
| `tts` | texte temps réel | voix (PCM) |
| `comp` | un morceau de texte | le même, corrigé (orthographe et grammaire) |
| `pred` | un texte en cours de frappe et les derniers tours du dialogue | des suites de mots proposées |

Le calcul est fait par **Mistral AI**, en ligne. Le serveur ne porte aucun
modèle. Il tient les connexions des clients, vérifie les jetons, adapte les
formats, borne la charge, et compte ce qui est consommé.

Usage visé : un utilisateur sourd ou malentendant, dans un navigateur, lit
la voix de son interlocuteur (`asr`), parle par le texte (`tts`), et fait
corriger son texte avant qu'il soit dit (`comp`). Pendant qu'il tape, le
serveur lui propose la suite de sa phrase (`pred`).

Ce document décrit `asr`, `tts` et `comp`, et le socle commun. `pred`
réutilise ce socle sans le changer : jetons, flux, configuration,
compteurs. Son interface et ses choix sont dans la
[SPEC TEXT-PREDICTION](../TEXT-PREDICTION/SPEC.md).

Le mediaserver est un second client. En JSR-309, c'est le
[SpeechProcessor](../SPEECH-PROCESSOR/SPEC.md). En conférence, la lecture
du T.140 est conçue dans la [SPEC TTS](../TTS/SPEC.md) et n'est pas codée.

## 2. Périmètre

| Sujet | Dedans | Dehors |
|---|---|---|
| Fournisseur | Mistral AI, API hébergée | modèle local |
| Clients | navigateur, mediaserver | Asterisk, SIP |
| Transport | WebSocket, `ws://` et `wss://` | WebRTC, RTP |
| Audio | PCM S16LE mono 16 kHz, dans les deux sens | codecs (Opus, G.711) |
| Jeton | créé par l'application, filtré par IP | compte utilisateur, OAuth |
| Réseau | streaming en IPv4 et IPv6, contrôle en IPv4 (§6.1) | proxy HTTP sortant, IPv6 sur le port de contrôle |
| Langue | celle que le client donne (`lang`) | détection de langue par le serveur |

## 3. Ce que le serveur réutilise du dépôt

| Élément | Emplacement |
|---|---|
| Réacteur WebSocket à un seul thread, serveur et client, `ws://` et `wss://` | `mcu/src/websocketserver.cpp`, `WebSocketServer::Connect` |
| Refus avant le 101 avec un code HTTP | `WebSocket::Reject(code, reason)` |
| Envoi depuis un autre thread, qui réveille le réacteur | `WebSocketConnection::SendMessage` |
| Serveur HTTP Abyss | `mcu/src/xmlrpcserver.cpp`, constructeur `XmlRpcServer(IPEndpoint)` |
| Adresses, littéraux, préfixes CIDR, résolution A et AAAA | `mcu/include/ipaddress.h` |
| Threads de travail | `mcu/include/worker.h` |
| Journal | `mcu/include/log.h` |

Quatre ajouts ont été faits à ce code partagé pour le serveur :

- `WebSocket::Close(code, reason)` envoie une trame Close. Sans elle, la
  pile coupait le TCP et le client ne recevait aucun code ;
- `WebSocket::GetRemoteEndpoint()` rend l'adresse du client, pour le
  journal ;
- `WebSocketServer::Init(IPEndpoint)` prend l'adresse d'écoute, et
  `WebSocketServer::Connect(url, listener, headers)` pose des en-têtes sur
  la requête d'ouverture. Ces en-têtes ne sont jamais journalisés ;
- `XmlRpcServer` initialise les globales d'Abyss une seule fois par
  processus. Un second `MIMETypeInit()` fait un `abort()`.

Le serveur ne lie ni libmedikit, ni les mixeurs, ni le moteur de conférence
(§11.1).

## 4. Ce que Mistral offre

### 4.1 Les trois services

| Fonction | Service Mistral | Protocole | Modèle par défaut |
|---|---|---|---|
| `asr` | Voxtral Realtime | WebSocket `wss://api.mistral.ai/v1/audio/transcriptions/realtime?model=…` | `voxtral-mini-transcribe-realtime-3-0` |
| `tts` | Voxtral TTS, en flux | HTTPS, `POST /v1/audio/speech`, réponse en flux | `voxtral-mini-tts-3-0` |
| `comp` | Chat completions, sans flux | HTTPS, `POST /v1/chat/completions` | `mistral-small-latest` |
| `pred` | le même service que `comp`, avec une autre consigne | HTTPS, `POST /v1/chat/completions` | `mistral-small-latest` |

Ce que chaque service impose au serveur :

- **ASR.** L'entrée est du `pcm_s16le`, 16 kHz mono, en trames binaires :
  c'est notre format, sans conversion. Le texte sort en morceaux **ajoutés
  à la fin, jamais corrigés**. La langue est imposée par le champ
  `language`. Le délai `target_streaming_delay_ms` règle le compromis entre
  vitesse et justesse.
- **TTS.** La sortie est en float32 petit-boutiste, 24 kHz : le serveur
  convertit en S16LE 16 kHz. La langue vient de la voix. Une voix est un
  identifiant, fourni par Mistral ou créé par l'API Voices depuis un
  échantillon. Mistral conseille moins de 300 mots par requête. Une
  modération peut refuser un texte avec un 403.
- **COMP.** Mistral n'a pas de service de correction : c'est une
  complétion de chat avec une consigne, et une réponse JSON demandée au
  modèle.

Prix affichés par Mistral le 2026-10-13 : 0,006 $ par minute d'audio pour
l'ASR, 0,016 $ par millier de caractères pour le TTS. Le chat est facturé
au token.

### 4.2 Les faits mesurés

Chaque fait porte sa date et le modèle mesuré. Les enregistrements bruts
du 2026-10-13, anonymisés, sont dans `mcu/tests/fixtures/speech/` : le faux
Mistral des tests les rejoue (§14).

**ASR, Voxtral Realtime**

| Point | Fait |
|---|---|
| Authentification | en-tête `Authorization: Bearer <clé>` sur l'ouverture du WebSocket |
| Audio | trames binaires WebSocket, PCM S16LE 16 kHz mono, telles quelles ; `session.created` annonce `audio_format: {pcm_s16le, 16000}` |
| Messages du client | `session.update` (`{"type":"session.update","session":{…}}`), `input_audio.flush`, `input_audio.end`. Tout autre `type` donne `error` puis la fermeture 1011 |
| Messages de Mistral | `session.created`, `session.updated`, `transcription.text.delta` (`text`, ajout seul), `transcription.done` (`text` complet, `usage`), `error` (`error.message`, `error.code`) |
| Langue | les modèles `3-0` acceptent `language` dans `session.update` (2026-10-22). Les modèles `2602` le refusaient : erreur 3051, puis fermeture |
| Délai | les modèles `3-0` ferment la session sur un délai hors de leurs valeurs : le serveur n'accepte que 80 à 1 200 ms, ou 2 400 ms (2026-10-22). Mesuré sur `2602` le 2026-10-13, premier mot après le début de l'audio : 240 ms → 1,5 s ; 2 400 ms → 3,1 s ; texte identique |
| Fin | `input_audio.flush` rend un `transcription.done` avec tout le texte du segment, morceaux déjà reçus compris. `input_audio.end` rend un `transcription.done` vide, puis Mistral ferme. Le serveur ne relaie que la partie que les morceaux n'ont pas portée |
| Silence | sans audio pendant environ 59 s : `error` 3804 « Timeout waiting for response », puis fermeture 1013 vers 62 s. Une pause longue doit donc fermer et rouvrir : c'est le rôle de `asr.pauseCloseSecs`, borné à 55 s |
| Facturation | `usage.prompt_audio_seconds` par session, à la seconde entière |
| Stabilité | le 2026-10-14, 6 sessions sur 8, envoyées au rythme réel, ont été fermées par Mistral : `error` 3800 (`vllm QueueOverflowError`), puis 1013. Le rythme d'envoi n'y changeait rien. La cause est chez Mistral |

**TTS, Voxtral TTS** (`POST /v1/audio/speech`)

| Point | Fait |
|---|---|
| Requête | JSON `{model, input, voice_id, response_format: "pcm", stream: true}`. `voice_id` est le champ documenté ; le serveur y met le `voiceId` de la configuration |
| Sans flux | réponse JSON `{"audio_data": "<base64>"}`. 10,3 s pour 4,9 s d'audio (2026-10-13) : inutilisable en direct |
| En flux | SSE (`text/event-stream`) : `event: speech.audio.delta`, `data: {"type":"speech.audio.delta","audio_data":"<base64>"}`. 8 événements pour 5 s d'audio |
| PCM | float32 petit-boutiste, 24 kHz, mono : 124 800 échantillons pour 5,2 s (mesuré sur `2603` le 2026-10-13, non documenté). Le serveur garde cette fréquence pour `3-0` (`MistralSpeech::Rate`) |
| Latence | premier morceau à 0,47 s, phrase de 5 s reçue en 1,02 s (2026-10-13) |
| Voix fournies | `GET /v1/audio/voices` : 66 voix fournies le 2026-11-23, dont 10 en français, toutes féminines (`voice_592`, `fr_marie_neutral`…). Le 2026-10-13, les 10 voix fournies étaient toutes anglaises |
| Voix propres | `POST /v1/audio/voices` avec `name`, `sample_audio` (base64), `sample_filename`, `languages`, `gender` : clonage depuis un échantillon. La politique d'usage de Mistral interdit de cloner une voix sans le consentement de la personne |

**COMP, chat completions** (`POST /v1/chat/completions`, `response_format: json_object`)

| Point | Fait |
|---|---|
| Positions | un modèle **ne sait pas compter les caractères** : les indices demandés au premier essai étaient tous faux. La consigne demande donc des paires `{"from": "<mot tapé>", "to": "<mot corrigé>"}`, et le serveur retrouve la position lui-même (§7.5) |
| Modèle | sur les dix cas de référence (§14.4), le 2026-10-14 : `mistral-small-latest` 10 sur 10, `ministral-8b` 5 sur 10. `ministral-8b` rate la grammaire (« je voudrait », « dix minute ») ; `ministral-14b` a rendu deux sorties fausses et une réponse en 19,6 s |
| Latence | `mistral-small` : 0,5 à 1,8 s par demande (2026-10-14) |
| Coût | environ 350 tokens par demande |
| Suite du texte | `comp` ne propose pas la suite du texte. Avec une consigne dédiée, `ministral-8b` rendait 4 bonnes suites sur 7 (2026-10-14). C'est une fonction à part, `pred`, avec `mistral-small-latest` : [SPEC TEXT-PREDICTION](../TEXT-PREDICTION/SPEC.md) §4 |

**Données** (lu le 2026-10-13 dans le *Data Processing Addendum* et les
*Commercial Terms* de Mistral)

- Entraînement : Mistral n'utilise pas les données client pour entraîner
  « sauf » accord ou absence de refus. Le document ne dit pas quel réglage
  s'applique par défaut à l'API.
- Rétention : aucune durée chiffrée pour les entrées et sorties de l'API.
  Une option « zero data retention » existe, sans description.
- Hébergement : non précisé. Les sous-traitants sont listés sur
  `trust.mistral.ai/subprocessors`.

Ces trois points ne sont pas réglés (§16).

### 4.3 Dépendances

| Besoin | Choix | Paquet el9 | Écarté, et pourquoi |
|---|---|---|---|
| Client HTTPS en flux | libcurl | `libcurl-devel` | un client maison : un parseur de réponse HTTP en morceaux à écrire et à durcir |
| JSON | nlohmann json | `json-devel` (EPEL) | json-c : API C plus lourde |
| Conversion du son TTS | libswresample | déjà lié par libmedikit | — |

L'ASR ne demande aucune dépendance : c'est le client WebSocket du dépôt.

## 5. Architecture

```
navigateur / application                 speech-server                         Mistral AI
                                   ┌──────────────────────────────┐
app ── POST /control/token ──────► │ Abyss (port de contrôle)     │
       (IP filtrée)                │   ControlHandler             │
                                   │                              │
client ── GET /streaming/asr/… ──► │ Réacteur WebSocket ──────────┼── wss ──► Realtime
         PCM ►   ◄ texte           │   (port de streaming)        │
                                   │   AsrSession : relais        │
client ── GET /streaming/tts/… ──► │   TtsSession ──► TaskPool ───┼── https ─► TTS
         texte ►  ◄ PCM            │   CompSession ─► TaskPool ───┼── https ─► Chat
                                   │   BackendProbe ──────────────┼── https ─► /v1/models
                                   └──────────────────────────────┘
```

Règles :

- **Deux ports.** Le port de contrôle (Abyss) ne reçoit que les adresses
  autorisées. Le port de streaming (WebSocket) reçoit tout le monde, et
  c'est le jeton qui filtre.
- **Un seul réacteur WebSocket**, à un seul thread. Il tient les connexions
  des clients et les connexions sortantes vers Mistral pour l'ASR. Une
  session ASR est un relais : ce qui arrive d'un côté repart de l'autre.
- **Tout ce qui peut attendre tourne dans le `TaskPool`** : une réserve de
  `mistral.workers` threads. Cela couvre les appels HTTPS (`tts`, `comp`)
  et l'ouverture de la session `asr`, qui résout un nom d'hôte. Un callback
  du réacteur ne bloque jamais : il met en file, et le thread de travail
  répond par `SendMessage`.
- **Une session = une connexion WebSocket = une fonction.** Aucun
  multiplexage. La fermeture d'un côté ferme l'autre.
- **Le serveur ne garde rien** : ni audio, ni texte, ni jeton au-delà de sa
  durée. Un redémarrage perd les jetons en cours : l'application en
  redemande un.

## 6. Interface de contrôle (HTTP, port de contrôle)

### 6.1 Filtrage par IP

Toute requête d'une adresse hors liste reçoit **403**, sans que le corps
soit lu. Le filtre vaut pour tous les chemins du port, `/status/general`
compris. La liste porte des adresses ou des préfixes CIDR (`control.allow`,
§8.2). Avec une liste vide, le serveur refuse de démarrer : un port de
contrôle ouvert à tous crée des jetons pour tous.

**Le port de contrôle n'écoute qu'en IPv4.** Abyss (xmlrpc-c 1.51) range
l'adresse du pair dans un `struct sockaddr` de 16 octets. Une adresse IPv6
y est tronquée : sur une socket double pile, un client `127.0.0.1` arrive
avec une adresse vide (mesuré le 2026-10-14). Et `ChannelUnixCreateFd`
refuse une socket IPv6. Le filtre ne peut donc être juste qu'en IPv4.
Conséquences :

- `control.listen` est une adresse IPv4 ;
- une entrée IPv6 dans `control.allow` est une erreur de configuration,
  car elle ne correspondrait jamais ;
- le port de streaming, lui, sert IPv4 et IPv6 (§8.3).

IPv6 sur le port de contrôle est un besoin noté (§16).

### 6.2 `POST /control/token`

Corps JSON :

```json
{ "function": "tts", "ttl": 3600, "account": "clinique-nord" }
```

| Champ | Règle |
|---|---|
| `function` | `asr`, `tts`, `comp` ou `pred`. Un jeton ne vaut que pour une fonction |
| `ttl` | secondes, 1 à 3 600. Absent : 3 600 |
| `account` | facultatif. Étiquette libre, 1 à 64 caractères `[A-Za-z0-9._-]`, choisie par l'application : un client final, un service. Le serveur ne l'interprète pas ; il la reporte dans les compteurs et le journal (§6.4, §10). Absente : `"-"` |

Un champ inconnu est refusé.

Réponse **201** :

```json
{ "token": "Qm9uam91ciBsZSBtb25kZS…", "function": "tts", "account": "clinique-nord", "expiresAt": "2026-10-13T15:04:05Z" }
```

Le jeton est **opaque** : 32 octets tirés par `RAND_bytes` (OpenSSL),
rendus en base64url (43 caractères). Le serveur le garde en mémoire avec sa
fonction, son compte et sa date de fin.

Un jeton est **à usage unique** : il est consommé à l'ouverture du flux, et
une seconde ouverture reçoit 403. L'application demande un jeton par flux.
C'est ce qui empêche un jeton copié d'une page de servir ailleurs.

| Code | Cause |
|---|---|
| 201 | jeton créé |
| 400 | corps vide, tronqué ou qui n'est pas du JSON valide ; champ inconnu ou invalide |
| 403 | adresse non autorisée |
| 404 | chemin inconnu |
| 405 | mauvaise méthode |
| 415 | `Content-Type` qui n'est pas `application/json` |

### 6.3 `GET /control/voices`

Rend les voix que le serveur accepte pour `tts` (§7.3) : alias, langue,
identifiant Mistral (`voiceId`). La liste vient de la configuration du
serveur, pas d'une copie côté application. Même règle que pour les codecs
du mediaserver : ce que le serveur sait de lui-même, c'est à lui qu'on le
demande.

### 6.4 `GET /status/general`

Même forme que celui du mediaserver (`docs/reference/status-http.md`) : JSON
par défaut, texte avec `?format=text`. Contenu :

- `server` : `product`, `version`, `pid`, `startedAt`, `uptimeSecs` ;
- `backend.apiKey` : `present` ou `absent`, jamais la clé ;
- `backend.mistral` : la dernière réponse de la sonde (`state` : `up`,
  `down` ou `unknown` ; `reason` ; `checkedAt`). La sonde est un
  `GET /v1/models` toutes les `mistral.probeSecs` secondes. Elle existe
  parce que les compteurs par service ne voient que le trafic : sans appel,
  ils ne sauraient ni qu'une panne commence, ni qu'elle finit ;
- `backend.asr`, `backend.tts`, `backend.comp`, `backend.pred` : `lastSuccess`,
  `lastFailure`, `lastError`, et `discarded`, le nombre de réponses jetées
  car inexploitables (§7.5) ;
- `sessions` : par fonction, `open`, `max`, `refused` (refus 429 cumulés) ;
- `tokens` : `live`, `issued`, `consumed`, `expiredUnused` ;
- `usage`, depuis le démarrage : `asrAudioSecs`, `ttsChars`, `compTokens`,
  `predTokens`. Ce sont les unités de facturation de Mistral : l'exploitant en
  déduit le coût sans seconde comptabilité. Le total, puis le détail par
  compte dans `usage.byAccount`.

Il n'y a **qu'une clé Mistral par serveur**. La ventilation par compte
n'existe que dans ces compteurs.

## 7. Interface de streaming (WebSocket, port de streaming)

### 7.1 Ouverture

```
GET /streaming/<fonction>/<jeton>?lang=fr&voice=fr-homme
```

| Code avant le 101 | Cause |
|---|---|
| 101 | flux ouvert |
| 404 | chemin qui n'a pas la forme `/streaming/<fonction>/<jeton>`, ou fonction inconnue |
| 503 | fonction non servie, ou `tts` sans voix configurée |
| 400 | paramètre inconnu ou répété, langue ou voix non servie, langue de plus de deux lettres pour `asr`, `delay` hors bornes |
| 429 | `limits.maxSessions` atteint pour cette fonction. C'est toujours le cas de `pred` tant que sa borne vaut 0, son défaut |
| 403 | jeton inconnu, expiré, déjà consommé, ou d'une autre fonction |
| 500 | erreur interne |

Les contrôles se font dans cet ordre : 404, 503, 400, 429, puis 403. Le
jeton est consommé en dernier. Ainsi, un client refusé pour une autre
raison garde son jeton et peut réessayer. Exemple : un 429 ne brûle pas le
jeton.

| Paramètre | Fonction | Défaut | Règle |
|---|---|---|---|
| `lang` | toutes | `fr` | code de langue court. Pour `asr`, deux lettres seulement |
| `voice` | `tts` | première voix de `lang` | alias d'une voix de la configuration |
| `delay` | `asr` | `1000` | millisecondes : 80 à 1 200, ou 2 400 exactement (§4.2) |

Un paramètre d'une autre fonction est un paramètre inconnu : 400.

Un Mistral injoignable ne donne **pas** de 503. Le savoir avant le 101
demanderait d'attendre Mistral dans le réacteur, qui sert toutes les
connexions. Le flux s'ouvre donc, et le serveur ne l'annonce prêt (`ready`)
qu'une fois Mistral prêt. Sinon, le client reçoit `error` fatal, puis la
fermeture 1013. Exemple pour `asr` : le 101 part tout de suite ; `ready`
part après le `session.updated` de Mistral.

Le jeton est dans le chemin parce qu'un navigateur ne peut pas poser
d'en-tête sur un WebSocket. Conséquence : **le serveur ne journalise jamais
un chemin de streaming en entier**. Le journal porte la fonction et les six
premiers caractères du jeton.

**Un seul chemin d'entrée, pour tout le monde.** Il n'existe aucune
ouverture sans jeton, pas même depuis une adresse de la liste du §6.1. Le
mediaserver fait comme l'application : il demande un jeton, puis ouvre le
flux (§12). Une seule règle à tester, une seule à auditer.

**`wss://` et les navigateurs.** Le port de streaming sert `ws://` ou
`wss://` selon `streaming.secure` (§8.2), avec le même transport TLS que le
mediaserver. Un navigateur impose deux choses que le serveur ne peut pas
contourner :

- une page servie en `https://` ne peut ouvrir qu'un `wss://` : en
  production, c'est donc toujours `wss://` ;
- le certificat doit être reconnu par le navigateur. Un certificat
  auto-signé comme `mcu.crt` est refusé sans recours. `streaming.cert` et
  `streaming.key` pointent donc sur un certificat d'une autorité connue,
  pour le nom DNS que la page utilise.

Le serveur ne vérifie pas l'en-tête `Origin` : le jeton suffit, et une
application qui a reçu un jeton a déjà passé le filtre du port de contrôle.

### 7.2 Règles communes

- Trames **texte** : un objet JSON par trame, avec un champ `type`.
- Trames **binaires** : PCM S16LE mono 16 kHz, dans les deux sens.
- Un message de plus de 64 Kio ferme le flux avec 1009.
- Premier message, du serveur : `ready`, avec `function` et les réglages
  retenus. Exemple : `{"type":"ready","function":"asr","rate":16000,"lang":"fr","delay":1000}`.
- `{"type":"error","reason":"…","fatal":true}` : `fatal` vaut `true` quand
  le serveur ferme juste après. Un message mal formé donne une erreur non
  fatale.
- Durées : un flux sans message du client pendant `limits.idleSecs` est
  fermé avec 1000 ; un flux dure au plus `limits.maxSessionSecs`. Ces deux
  bornes bornent aussi la dépense.

| Code de fermeture | Sens |
|---|---|
| 1000 | fin normale : à l'initiative du client, après `done` en `asr`, ou sur une borne de durée |
| 1001 | arrêt du serveur |
| 1009 | message trop gros |
| 1011 | erreur interne du serveur |
| 1013 | Mistral indisponible, ou tombé en cours de flux |

Le client qui veut reprendre rouvre un flux, avec un **nouveau** jeton.

Le serveur ne reprend jamais seul une session Mistral tombée : un relais
ASR qui reprendrait perdrait de l'audio sans le dire. Il ferme, et le
client sait qu'il manque un morceau.

Le paramètre `lang` : pour `tts`, il choisit la voix par défaut ; pour
`comp`, il entre dans la consigne ; pour `asr`, il est imposé à Mistral.

### 7.3 `tts` : du texte vers la voix

Le client envoie son texte **au fil de la frappe**, avec la sémantique
T.140 :

```json
{ "type": "text", "text": "Bonjour, je sus\bis en retard." }
```

- U+0008 efface le caractère précédent **pas encore parti en synthèse**.
  U+2028 ou `\n` termine la phrase. Un effacement qui remonte plus loin est
  ignoré : voir « Les corrections » plus bas.
- Le serveur accumule, puis envoie une phrase à Mistral sur une ponctuation
  finale (`.`, `?`, `!`, `…`) **suivie d'un blanc**, sur une fin de ligne,
  ou après un silence de frappe (`tts.phraseSilenceMs`). Une ponctuation
  seule ne coupe pas : « 3.5 » et « ives.fr » restent entiers. Une phrase
  sans fin de plus de 1 500 octets est coupée à son dernier blanc, parce
  que Mistral conseille moins de 300 mots par requête. Le découpeur est une
  classe pure, `PhraseSplitter`.
- `{"type":"flush"}` force l'envoi de ce qui est accumulé.
- `{"type":"stop"}` vide la file et abandonne la phrase en cours. Le
  serveur répond `{"type":"stopped","ids":[…]}`.

Le serveur répond, dans l'ordre des phrases :

```json
{ "type": "say", "id": 7, "text": "Bonjour, je suis en retard." }
… trames binaires (PCM de la phrase 7) …
{ "type": "done", "id": 7 }
```

Les trames binaires entre un `say` et son `done` appartiennent à une seule
phrase. Le serveur envoie plus vite que le temps réel ; le client tamponne.
Une seule phrase est en synthèse à la fois, pour garder l'ordre. Après
`stopped`, plus aucune trame binaire n'arrive, même si Mistral continue
d'envoyer la phrase abandonnée.

**Les corrections.** Le serveur dit ce qu'on lui envoie, et ne revient
jamais sur une phrase envoyée. Corriger du texte déjà dit est l'affaire du
client. Le mediaserver, qui reçoit la bulle T.140 de l'utilisateur, voit
l'effacement qui remonte dans du texte déjà dit. Il envoie alors lui-même
l'annonce et le texte retapé, par exemple « Correction : deux pizzas pour
ce soir. ». Il peut d'abord envoyer `stop`, pour que les phrases encore en
file ne soient pas dites
([SpeechProcessor](../SPEECH-PROCESSOR/SPEC.md) §7.5).

`ready` porte la voix retenue et la langue :
`{"type":"ready","function":"tts","rate":16000,"voice":"fr-homme","lang":"fr"}`.

**Les voix.** `voice` est un **alias** défini dans la configuration du
serveur (`voices`, §8.2). Un client de streaming ne donne jamais un
identifiant Mistral. Sans `voice`, c'est la première voix de la langue. Une
voix inconnue : 400.

**Les erreurs.** Un 403 de modération Mistral sur une phrase donne
`{"type":"error","id":7,"reason":"rejected","fatal":false}` : la phrase
suivante part. Tout autre échec de Mistral donne `error` fatal « backend
unavailable », puis 1013. Le corps d'une réponse d'erreur n'est ni lu ni
journalisé : il pourrait citer le texte de l'utilisateur.

**Le compteur.** `usage.ttsChars` compte les caractères envoyés à Mistral,
en caractères et non en octets, au moment de la requête.

### 7.4 `asr` : de la voix vers le texte

Le client attend `ready`, puis envoie des trames binaires de 20 à 500 ms,
au rythme réel. Le serveur les relaie telles quelles vers Mistral.

`ready` part quand Mistral a accepté la session, donc sa langue et son
délai. Sans `session.updated` 10 s après la demande, le client reçoit
`error` fatal « backend timeout », puis 1013.

Le serveur ne tamponne l'audio que pendant une ouverture de session
Mistral : l'audio reçu avant `ready`, ou à la reprise après une pause
longue. Le tampon tient 5 s. Il part en trames de 100 ms dès que Mistral
est prêt. Au-delà de 5 s, l'audio est jeté et le client reçoit une `error`
non fatale « audio dropped while the backend opens ».

Le serveur rend le texte par morceaux, ajoutés à la fin :

```json
{ "type": "text", "text": " en retard" }
```

**Pas de correction après coup.** Mistral rend des morceaux ajoutés à la
fin, jamais repris. Le serveur est donc un relais, sans U+0008. Le
paramètre `delay` laisse le client choisir entre vitesse et justesse.

Une autre voie existe, et elle est écartée : ouvrir deux sessions Mistral
par flux, une rapide affichée tout de suite et une lente qui fait foi, puis
effacer et réécrire. Le coût de l'ASR doublerait, et l'alignement des deux
textes serait un algorithme à écrire. Elle reste possible sans changer le
protocole du client : U+0008 est déjà dans la sémantique.

**La pause.** `{"type":"pause"}` : le serveur cesse de relayer, jette
l'audio reçu, et envoie `input_audio.flush` à Mistral pour recevoir tout de
suite le texte en attente. `{"type":"resume"}` reprend. Si la pause dure
plus de `asr.pauseCloseSecs`, le serveur ferme la session Mistral et la
rouvre à la reprise : Mistral ferme de lui-même une session muette après
60 s environ (§4.2).

Le serveur ne détecte pas le silence lui-même. Les clés `asr.vad` et
`asr.silenceMs` sont lues et sans effet (§16).

**La fin.** `{"type":"done"}` : le serveur envoie `input_audio.flush` puis
`input_audio.end`, relaie le texte restant, et ferme avec 1000 quand
Mistral a fermé, ou au plus tard 5 s après.

**Les erreurs**, toutes fatales et suivies de 1013 :

| `reason` | Sens |
|---|---|
| `backend unavailable` | Mistral injoignable à l'ouverture |
| `backend timeout` | Mistral n'a pas confirmé la session en 10 s |
| `backend closed` | Mistral a fermé ou est tombé en cours de flux |

Une erreur de Mistral pendant une pause (le délai de silence, 3804) est
attendue : elle ne compte pas comme un échec dans `/status/general`.

### 7.5 `comp` : corriger le texte avant qu'il soit dit

`comp` sert la synthèse : le texte part au mediaserver en T.140, et c'est ce
texte qui est dit. Il doit donc être juste **avant** de partir. Le client
découpe et décide ; le serveur corrige, sans rien garder entre deux
demandes.

```
navigateur ── WS comp ──────────► speech-server   (corrige)
    │  ◄── texte corrigé + changements ──┘
    │
    └── appel (T.140, texte validé) ──► mediaserver ── WS tts ──► speech-server ──► voix
```

**La demande.** Le client envoie un morceau de texte : en général les
derniers mots terminés, pas encore partis. Il joint en lecture seule la fin
du texte qui le précède, parce que la grammaire en dépend (« je voudrait »
ne se corrige qu'en voyant « je ») :

```json
{ "type": "check", "id": 7, "context": "Bonjour je voudrais", "text": " une piza svp" }
```

`id` est un nombre ou une chaîne, choisi par le client et repris dans la
réponse. `text` et `context` font au plus 500 caractères chacun. Seuls les
mots de `text` sont corrigés.

**La réponse.**

```json
{ "type": "checked", "id": 7, "text": " une pizza svp",
  "changes": [ { "start": 5, "end": 9, "from": "piza", "to": "pizza" } ] }
```

`text` est le morceau corrigé. `changes` dit où, dans le morceau **envoyé** :
`[start, end)` en unités UTF-16, celles des chaînes JavaScript. Sans
changement, `changes` est vide et `text` est identique à la demande.

**Le serveur ne réécrit pas, il corrige des mots.** Le modèle rend des
paires « mot tapé → mot corrigé », jamais un texte réécrit, jamais des
positions : un modèle ne sait pas compter les caractères (§4.2), et un
modèle à qui l'on demande un texte corrigé finit par reformuler. Le serveur
relit la réponse avant d'en tirer quoi que ce soit :

- un JSON mal formé est jeté, compté dans `backend.comp.discarded`, et la
  demande reçoit une `error` non fatale ;
- chaque `from` est cherché dans `text`, en mots entiers, de gauche à
  droite après la correction précédente. Introuvable, la paire est jetée ;
- une paire qui change plus de 2 lettres, ou plus d'un tiers du mot, est
  jetée : c'est une réécriture, pas une correction. Exemple : « Jai » →
  « J'ai » passe (aucune lettre changée) ; « Pouvez » → « Pouvez-vous » est
  jeté (quatre lettres ajoutées).

**Une demande en cours à la fois.** Une demande qui arrive pendant une autre
attend. Une troisième remplace celle qui attend, et la remplacée reçoit
`{"type":"error","id":…,"reason":"superseded","fatal":false}`. Un échec de
Mistral sur une demande donne une `error` non fatale avec son `id` : chaque
demande est indépendante, et le client peut envoyer son texte tel quel.

`lang` (§7.1) entre dans la consigne. Le modèle est de la configuration
(`comp.model`). La consigne est versionnée dans le dépôt
(`mcu/src/speech/comp_prompt.txt`), avec ses cas de référence (§14.4).

**Ce que fait le client** (recommandé, hors serveur) :

1. envoyer `check` dès 3 mots terminés, une ponctuation, ou 0,8 s sans
   frappe, au premier des trois ; jamais le mot en cours ;
2. sans changement, envoyer le morceau en T.140 tout de suite ;
3. avec des changements, les proposer, et n'envoyer qu'à la validation
   (Entrée, ou un clic) : une correction imposée en silence trahirait
   l'utilisateur ;
4. pour corriger du texte déjà parti, l'effacer en T.140 et renvoyer la
   version corrigée : le mediaserver annonce la correction (§7.3) ;
5. Entrée ferme la bulle par U+2028.

`comp` ne propose pas la suite du texte : c'est le rôle de la fonction
`pred` ([SPEC TEXT-PREDICTION](../TEXT-PREDICTION/SPEC.md)).

## 8. Le secret et la configuration

### 8.1 La clé Mistral

**Le mécanisme.** L'exploitant pose la clé dans
`/etc/mediaserver/speech-api.key`, en `0600 root`. Avant chaque démarrage,
l'unité systemd la copie, en root, dans `/run/speech-server/api.key` : un
répertoire en mémoire (`RuntimeDirectory`, `0700`), réservé au compte
`speech`, qui disparaît à l'arrêt. Le serveur la lit là.

La clé n'est donc ni dans `argv` (visible dans `ps`), ni dans
l'environnement (visible dans `/proc/<pid>/environ`, hérité par tout
processus fils), ni dans le fichier de configuration (qui finit dans les
tickets et les dépôts). L'original reste lisible par root seul.

**La variante chiffrée.** Un drop-in ajoute
`LoadCredentialEncrypted=mistral-api-key:…` (systemd 250 ou plus). Le
fichier sur disque est chiffré par `systemd-creds encrypt`, avec le TPM
s'il existe, sinon avec la clé d'hôte. Un fichier copié hors de la machine
est illisible. Deux contraintes : ne jamais sauvegarder la clé d'hôte avec
le fichier chiffré ; rechiffrer après une réinstallation.

**L'ordre de recherche de la clé** par le serveur :

1. le chemin de `--api-key-file` ;
2. sinon `$CREDENTIALS_DIRECTORY/mistral-api-key`, quand systemd pose cette
   variable (variante chiffrée) ;
3. sinon `/run/speech-server/api.key`.

**Pourquoi pas `LoadCredential=` dans l'unité livrée.** Dans un conteneur
LXC Proxmox, l'hôte ajoute à tous les services un drop-in
`zzz-lxc-service.conf` qui vide `LoadCredential=`. Remise après lui, la
directive pose bien `$CREDENTIALS_DIRECTORY`, mais le répertoire reste
vide : le montage `ramfs` est refusé (`EACCES`), et le `tmpfs` de repli
n'atteint pas le service (mesuré sur dev71 le 2026-10-14). La copie par
`ExecStartPre` fonctionne partout, avec la même protection.

Dans un tel conteneur, la variante chiffrée ne fonctionne pas non plus :
`systemd-creds` ne crée pas sa clé d'hôte (« Failed to setup credentials
host key »). Une clé chiffrée sur disque demande une VM avec un TPM
virtuel, ou un gestionnaire de secrets.

**Les voies écartées :**

- un gestionnaire de secrets (Vault, OpenBao, KMS) : rotation, audit et
  révocation centrale, mais un service de plus, un client de plus, et un
  second secret à protéger pour parler au coffre ;
- un champ dans la configuration : la clé se retrouverait dans tout `cat`
  du fichier et tout ticket qui le cite.

**Les règles :**

- le serveur lit la clé **une fois** au démarrage, la garde en mémoire, et
  ne l'écrit nulle part. `/status/general` dit `present` ou `absent`, rien
  de plus ;
- sans clé, ou avec une clé lisible par d'autres que son propriétaire, le
  serveur refuse de démarrer ;
- **changer de clé** : créer une seconde clé dans la console Mistral,
  remplacer le fichier, redémarrer le service, révoquer l'ancienne. Un
  rechargement ne suffit pas. Le redémarrage coupe les flux quelques
  secondes ;
- le paquet **ne livre aucun fichier de clé**, même vide.

Les commandes de pose de la clé sont dans la doc exploitant :
[SPEECH-SERVER.md](../../SPEECH-SERVER.md) §3.

### 8.2 La configuration : un fichier JSON

La configuration vit dans un fichier JSON,
`/etc/mediaserver/speech-config.json`. Trois raisons : les listes
(adresses, voix) se lisent une par ligne ; le fichier se **recharge sans
redémarrer** ; la clé Mistral n'y figure pas.

La ligne de commande ne porte que trois options :

| Option | Défaut | Rôle |
|---|---|---|
| `--config <chemin>` | `/etc/mediaserver/speech-config.json` | le fichier |
| `--api-key-file <chemin>` | voir §8.1 | la clé |
| `--check` | — | lit le fichier et la clé, dit ce qui ne va pas, sort sans écouter |

Le fichier, avec toutes ses clés et leurs défauts. Une clé absente prend
son défaut. Une clé inconnue est une **erreur** : une faute de frappe ne
doit pas passer en silence.

```json
{
  "control": {
    "listen": "0.0.0.0",
    "port": 9200,
    "allow": ["10.0.0.0/8", "192.0.2.7"]
  },
  "streaming": {
    "listen": "::",
    "port": 9201,
    "secure": false,
    "cert": "/etc/mediaserver/mcu.crt",
    "key": "/etc/mediaserver/mcu.key"
  },
  "mistral": {
    "url": "https://api.mistral.ai",
    "workers": 10,
    "probeSecs": 30
  },
  "limits": {
    "maxSessions": { "asr": 20, "tts": 20, "comp": 20, "pred": 0 },
    "idleSecs": 60,
    "maxSessionSecs": 3600
  },
  "voices": [
    { "alias": "fr-homme", "lang": "fr", "voiceId": "<identifiant Mistral>" }
  ],
  "tts":  { "model": "voxtral-mini-tts-3-0", "phraseSilenceMs": 1500 },
  "asr":  { "model": "voxtral-mini-transcribe-realtime-3-0", "vad": false, "silenceMs": 1500, "pauseCloseSecs": 30 },
  "comp": { "model": "mistral-small-latest" },
  "pred": { "model": "mistral-small-latest" }
}
```

`control.allow` n'a pas de défaut : elle est obligatoire.

| Clé | Rôle | Renvoi |
|---|---|---|
| `control.listen` | adresse IPv4 d'écoute du port de contrôle | §6.1 |
| `control.allow` | obligatoire, non vide : adresses IPv4 ou préfixes CIDR IPv4 autorisés sur le contrôle. Le mediaserver y figure | §6.1, §12 |
| `streaming.listen` | adresse d'écoute du port de streaming, IPv4 ou IPv6 ; `::` sert les deux | §8.3 |
| `streaming.secure`, `cert`, `key` | `wss://`. Les défauts (`mcu.crt`, `mcu.key`) ne servent qu'aux essais : un navigateur veut un certificat d'une autorité connue | §7.1, §9 |
| `mistral.url` | base des appels, pour un relais ou le faux Mistral des tests | §14 |
| `mistral.workers` | 1 à 64 threads qui attendent Mistral : ouvertures `asr`, phrases `tts`, demandes `comp` et `pred`. Une phrase `tts` en cours occupe un thread : au-delà de `workers` flux qui parlent en même temps, les phrases attendent leur tour | §5 |
| `mistral.probeSecs` | période de la sonde, 0 à 3 600 s ; `0` la coupe | §6.4 |
| `limits.maxSessions.<fonction>` | flux ouverts au plus ; `0` coupe la fonction. Défaut : 20, sauf `pred` qui vaut 0 | §7.1 |
| `voices` | sans voix, les flux `tts` reçoivent 503. La première voix d'une langue est celle par défaut | §7.3 |
| `asr.pauseCloseSecs` | 1 à 55 s | §7.4 |
| `asr.vad`, `asr.silenceMs` | lues, sans effet | §16 |
| `asr.model`, `tts.model`, `comp.model`, `pred.model` | modèle Mistral de la fonction. Un flux garde celui de son ouverture | §4.1 |

Les bornes de chaque clé sont dans la doc exploitant
([SPEECH-SERVER.md](../../SPEECH-SERVER.md) §4.2).

**Démarrage.** Fichier absent, JSON invalide, clé inconnue ou hors bornes,
`control.allow` vide ou porteuse d'une entrée IPv6, `control.listen` en
IPv6, deux ports égaux, clé Mistral absente : le serveur écrit la cause
dans le journal et sort avec le code 78. L'unité ne le relance pas sur ce
code (§11.2).

**Rechargement.** `SIGHUP` relit le fichier. Se rechargent sans couper un
flux : `control.allow`, `limits`, `voices`, `tts`, `asr`, `comp`, `pred`. Demandent
un redémarrage : `control.listen`, `control.port`, `streaming.*`,
`mistral.*` ; le journal signale un tel changement en attente. Un fichier
invalide au rechargement est **ignoré en entier**, et la configuration en
cours reste. Le serveur ne relit jamais la clé Mistral sur `SIGHUP`. Un
flux ouvert garde la configuration de son ouverture.

### 8.3 IPv6

Le port de streaming écoute par défaut sur `::`, sans `IPV6_V6ONLY` : il
sert IPv4 et IPv6. `streaming.listen` accepte une adresse de l'une ou
l'autre famille. Le port de contrôle est IPv4 seul (§6.1). Les connexions
sortantes vers Mistral passent par `IPAddress::Resolve` (A et AAAA) et par
libcurl, qui essaie les deux familles.

## 9. Sécurité

- Le port de contrôle n'est joignable que des adresses listées. Il ne
  porte aucun secret dans ses réponses.
- Le port de streaming est public. Il n'accepte que des jetons vivants, à
  usage unique, d'une fonction donnée. Il borne les sessions, leur durée,
  et leur silence.
- Le jeton n'est **jamais** écrit en entier dans un journal.
- `wss://` est **obligatoire** en production : le jeton passe dans l'URL,
  le texte et la voix sont des données personnelles, et un navigateur en
  `https://` ne sait rien ouvrir d'autre (§7.1).
- Le port de contrôle reste en HTTP : il n'est joint que par des serveurs
  (l'application, le mediaserver) sur le réseau d'administration, jamais
  par un navigateur. S'il doit traverser un réseau non sûr, un relais TLS
  devant lui (nginx, HAProxy) le couvre sans rien changer au serveur.
- Les données traitées (voix, texte) **quittent l'infrastructure** vers
  Mistral, sous-traitant au sens du RGPD. L'information des utilisateurs
  est portée par l'application. Ce que Mistral fait de ces données n'est
  pas établi (§4.2, §16).
- Une voie de repli existe pour l'ASR seulement. Les poids de Voxtral
  Realtime sont en Apache 2.0 : un serveur local derrière `mistral.url`
  pourrait ramener l'ASR sur place. Les poids de Voxtral TTS sont en
  CC BY-NC d'après l'annonce de Mistral, donc **interdits en usage
  commercial** : le TTS reste en ligne, sauf licence négociée.
- **Une seule clé Mistral par serveur.** Tous les comptes passent par elle.
  Le champ `account` (§6.2) ne sert qu'à ventiler les compteurs.
- Le clonage de voix exige le consentement de la personne clonée
  (conditions d'usage de Mistral). Seules des voix fournies par Mistral, ou
  des voix clonées avec ce consentement, entrent dans `voices`.

## 10. Observabilité

- `/status/general` (§6.4) sur le port de contrôle.
- Le journal porte une ligne à l'ouverture et à la fermeture de chaque
  flux : fonction, `account`, jeton tronqué, adresse du client, durée,
  unités consommées. Il porte une ligne par échec Mistral, avec le code
  HTTP ou le code de fermeture, et une ligne à chaque changement d'état de
  la sonde. Il ne porte jamais le contenu, texte ou audio.
- Le journal sort sur stdout et stderr. C'est l'unité qui l'écrit dans
  `/var/log/speech-server.log`. Le paquet livre sa rotation
  (`speech-server.logrotate`).
- Arrêt : `SIGTERM` ferme les flux avec 1001, puis les sessions Mistral,
  puis sort.

## 11. Construction et livraison

### 11.1 Construction

- La cible `speech-server` de `mcu/Makefile` lie ses objets propres
  (`SPEECHOBJS`) et les objets réutilisés du §3 (`SPEECHREUSEDOBJS`), avec
  Abyss, OpenSSL, libcurl, libswresample et libavutil. Elle **ne lie pas**
  libmedikit, le reste de ffmpeg, ni les mixeurs.
- `SPEECHOBJS` n'entre jamais dans `OBJS`. Le binaire `mcu` ne prend du
  serveur que les objets de son client speech (`SPEECHCLIENTOBJS`).
- `install.ksh prereq` installe `libcurl-devel` et `json-devel` (Debian :
  `libcurl4-openssl-dev`, `nlohmann-json3-dev`). `install.ksh localcompile`
  bâtit aussi `speech-server`.
- La version est celle du mediaserver (`mcu/include/version.h`) : un seul
  numéro, une seule chaîne de livraison.
- Le serveur n'ouvre aucun fichier de journal lui-même (§10).

### 11.2 Un service systemd à part : `speech-server.service`

Le binaire a sa propre unité, indépendante de `mediaserver.service`. Il
démarre, s'arrête et se relance seul, et peut tourner sur une autre
machine. Aucun des deux services ne dépend de l'autre au démarrage : le
mediaserver sans `speech-server` sert les appels et refuse la parole.

L'unité est le fichier `speech-server.service`, à la racine du dépôt. Ce
qui ne se devine pas en la lisant :

- **La clé** est copiée par `ExecStartPre=+`, en root, dans le
  `RuntimeDirectory` (§8.1). L'unité n'emploie pas `LoadCredential=`.
- **`User=speech`** est un compte système créé par le paquet, sans shell ni
  dossier personnel. Les deux ports sont au-dessus de 1024 : rien ne
  demande root.
- **`ProtectSystem=strict`** rend tout le système en lecture seule pour le
  service. Le fichier de journal est ouvert par systemd, avant le
  changement d'utilisateur : `append:` fonctionne donc sans exception
  (vérifié sur AlmaLinux 9 le 2026-10-14).
- **`ExecReload`** vérifie d'abord le fichier (`--check`), puis envoie
  `SIGHUP`. `systemctl reload speech-server` échoue donc sur un fichier
  invalide, et la configuration en cours reste.
- **`RestartPreventExitStatus=78`** : un fichier ou une clé invalide donne
  le code 78, et un redémarrage n'y peut rien. Sur toute autre erreur,
  `Restart=on-failure` relance.
- **`LimitCORE=0`** : la clé est en mémoire. Pour un diagnostic, un drop-in
  relève la limite le temps de reproduire.
- **`RestrictAddressFamilies`** autorise `AF_UNIX`, parce que libcurl et la
  résolution de noms en ont besoin.
- **`TimeoutStopSec=15`** : l'arrêt ferme les flux puis les sessions
  Mistral dans ce délai.

### 11.3 Paquets

| | RPM (`mcumediaserver.spec`) | `.deb` (`install.ksh deb`) |
|---|---|---|
| Paquet | sous-paquet `mediaserver-speech` | `mediaserver-speech` |
| Binaire | `/opt/ives/bin/speech-server` | idem |
| Unité | `%{_unitdir}/speech-server.service` | `/lib/systemd/system/speech-server.service` |
| Configuration | `/etc/mediaserver/speech-config.json`, `%config(noreplace)` | idem, `conffiles` |
| Rotation du journal | `/etc/logrotate.d/speech-server`, `%config(noreplace)` | idem |
| Clé | non livrée ; posée par l'exploitant | idem |
| Compte | `speech`, créé en `%pre` | créé en `preinst` |

Le paquet ne dépend pas de celui du mediaserver. Il possède lui aussi le
répertoire `/etc/mediaserver/`, ce que RPM et dpkg admettent. On l'installe
donc seul sur une machine dédiée. Le paquet du mediaserver ne possède que
son binaire dans `/opt/ives/bin`.

Le service n'est **pas activé** à l'installation : sans clé, il ne démarre
pas. À l'installation, le paquet dit ce qui reste à faire : clé absente,
clé lisible par d'autres que root, conteneur LXC détecté.

L'installation est vérifiée sur AlmaLinux 9. Elle ne l'est pas sur Debian
ni sur Ubuntu (§16).

## 12. Le mediaserver comme client

Le mediaserver utilise **exactement le même mécanisme que n'importe quel
client**. Rien ne le distingue côté `speech-server`.

Pour chaque flux dont il a besoin :

1. le mediaserver demande un jeton de la fonction (`asr` ou `tts`) par
   `POST /control/token` (§6.2). Son adresse figure donc dans
   `control.allow` ;
2. il ouvre **une connexion WebSocket par flux** sur
   `/streaming/<fonction>/<jeton>`, avec `WebSocketServer::Connect`
   (`ws://` ou `wss://`, selon l'URL configurée) ;
3. il parle le protocole du §7.3 ou du §7.4 tel quel ;
4. à la fin, il ferme le flux. Une session qui tombe rouvre un flux avec un
   **nouveau** jeton, puisque chacun est à usage unique.

Il lit aussi `/status/general` (§6.4), pour savoir si la parole est
disponible.

Le côté mediaserver (options, flux gardés ouverts, reprise) est conçu dans
la [SPEC SpeechProcessor](../SPEECH-PROCESSOR/SPEC.md) §5.

## 13. Implémentation

### 13.1 Vue d'ensemble

| Lot | Contenu | État |
|---|---|---|
| 0 | sonde du fil Mistral, mesures | fait (§4.2) |
| 1 | squelette : deux ports, filtrage IP, jetons, configuration, clé, `/status/general`, arrêt | fait |
| 2 | `asr` : relais vers Voxtral Realtime | fait |
| 3 | `tts` : découpeur, file, appels libcurl, conversion PCM | fait |
| 4 | `comp` : consigne, relecture de la réponse | fait |
| 5 | livraison : paquets, unité, compte, doc exploitant | fait sur AlmaLinux 9 (§16) |
| 6 | le mediaserver client | conçu et suivi dans la [SPEC SpeechProcessor](../SPEECH-PROCESSOR/SPEC.md) |

Arborescence :

```
mcu/include/speech/          en-têtes
mcu/src/speech/              sources ; speechmain.cpp porte le main()
mcu/tests/                   test_speech_*.cpp, joués par make check
mcu/tests/fixtures/speech/   rejeux Mistral enregistrés par la sonde
```

### 13.2 Lot 0 : la sonde

La sonde a produit les faits du §4.2 et les enregistrements de
`mcu/tests/fixtures/speech/`, qui font foi pour le faux Mistral des tests.

#### 13.2.1 Les voix

Une voix de `voices` (§8.2) est soit une voix fournie par Mistral, soit une
voix clonée par IVèS. Mistral fournit des voix françaises, toutes féminines
à ce jour (§4.2).

Pour cloner une voix :

1. **Consentement écrit** de la personne, conservé par IVèS. Il dit
   l'usage (voix de synthèse du service), la durée, et le droit de retrait.
   La politique d'usage de Mistral interdit le clonage sans lui.
2. **Échantillon** : 10 à 20 s de parole française lue calmement, WAV mono,
   sans bruit de fond ni musique.
3. **Création** : `POST /v1/audio/voices` avec `name`, `sample_audio`
   (base64), `sample_filename`, `languages: ["fr"]`, `gender`. La voix reste
   privée au compte. Noter son `id`.
4. **Écoute** d'une phrase de test par au moins deux personnes : accent,
   rythme, intelligibilité. Une voix qui ne convient pas est supprimée
   (`DELETE`) et refaite avec un autre échantillon.
5. **Configuration** : la voix entre dans `voices` avec un alias neutre
   (`fr-homme`), jamais le nom de la personne.
6. **Retrait** : si la personne retire son accord, la voix est supprimée
   chez Mistral et retirée de `voices`. Les clients qui la demandent
   reçoivent 400.

Le fichier livré déclare `fr-homme` sur `en_paul_neutral`, une voix
anglaise de Mistral qui prononce un français intelligible. C'est un exemple
à remplacer.

### 13.3 Lot 1 : le squelette

Tout ce qui ne dépend pas de Mistral.

| Classe | Fichier | Rôle | Test |
|---|---|---|---|
| `SpeechConfig`, `SpeechConfigHolder` | `speech/speechconfig.{h,cpp}` | lit le JSON du §8.2 ; clé inconnue = erreur ; objet immuable ; le porteur le remplace d'un bloc au `SIGHUP` | `test_speech_config.cpp` |
| `AllowList` | `speech/allowlist.{h,cpp}` | liste de préfixes, `Allows(IPAddress)` | `test_speech_allowlist.cpp` |
| `TokenStore` | `speech/tokenstore.{h,cpp}` | création (`RAND_bytes`), consommation sous verrou, expiration, compteurs | `test_speech_tokens.cpp` |
| `UsageCounters` | `speech/usage.{h,cpp}` | compteurs globaux et par `account` ; un compte apparaît dès son premier jeton | `test_speech_tokens.cpp` |
| `ControlHandler` | `speech/controlhandler.{h,cpp}` | filtre IP sur tous les chemins, puis les trois routes du §6 | `test_speech_control.cpp` |
| `SpeechStatus` | `speech/speechstatus.{h,cpp}` | une collecte, deux rendus | `test_speech_control.cpp` |
| `StreamingHandler` | `speech/streaminghandler.{h,cpp}` | contrôles du §7.1 dans l'ordre, puis remise de la connexion à la session que rend la fabrique de la fonction ; possède les sessions ; un thread vérifie leurs bornes | `test_speech_streaming.cpp` |
| `SpeechSession` | `speech/speechsession.{h,cpp}` | base des sessions : `ready`, `error`, bornes de durée, taille de message, fermeture avec code | `test_speech_streaming.cpp` |
| `speechmain.cpp` | `speech/speechmain.cpp` | options, clé, `--check`, signaux | `test_speech_server.cpp`, qui lance le vrai binaire |

Pièges :

- Le réacteur WebSocket a un seul thread. `StreamingHandler` ne fait
  **rien** de bloquant : consommer un jeton est un accès à une table sous
  verrou court.
- Chaque fonction a sa fabrique, posée dans `speechmain.cpp` par
  `StreamingHandler::SetFactory`. Une fonction sans fabrique répond 503.
- Les signaux sont bloqués avant la création du premier thread, puis
  attendus par `sigwait` dans un thread dédié. Le rechargement et l'arrêt
  sont donc du code ordinaire, jamais un gestionnaire de signal.
- `XmlRpcServer(IPEndpoint)` n'a ni profil d'adressage, ni route `/stop`,
  ni fichier `http.log`.

### 13.4 Lot 2 : `asr`

| Classe | Fichier | Rôle | Test |
|---|---|---|---|
| `TaskPool` | `speech/taskpool.{h,cpp}` | `mistral.workers` threads, file de tâches (§5) | `test_speech_asr.cpp` |
| `BackendHealth` | `speech/backendhealth.{h,cpp}` | dernier succès, dernier échec et son motif, réponses jetées, par service | `test_speech_asr.cpp` |
| `BackendProbe` | `speech/backendprobe.{h,cpp}` | la sonde `GET /v1/models` (§6.4) | `test_speech_probe.cpp` |
| `SpeechBackend` | `speech/speechbackend.h` | ce qu'une session reçoit pour joindre Mistral et compter : réacteur, `TaskPool`, clé, compteurs, santé | — |
| `MistralRealtimeClient` | `speech/mistralrealtime.{h,cpp}` | la connexion sortante : en-tête `Authorization`, `session.update`, événements décodés. Chaque événement nomme son client : une session rouverte ignore les événements tardifs de la précédente | `test_speech_asr.cpp` |
| `AsrSession` | `speech/asrsession.{h,cpp}` | relais, `pause`/`resume`, fermeture de Mistral après `pauseCloseSecs` et réouverture, `done`, délais d'ouverture et de fin | `test_speech_asr.cpp` |
| `FakeMistralRealtime` | `tests/fake_mistral_realtime.h` | faux Voxtral Realtime : rejoue les morceaux d'un enregistrement, un par trame audio reçue | — |

La vérification TLS sortante est celle du mediaserver : le magasin du
système, le nom d'hôte contrôlé.

Piège : `WebSocketServer::Init()` rend la main avant que son thread appelle
`listen()`. Un test qui se connecte tout de suite au faux Mistral échoue
parfois : il attend donc que le port réponde.

### 13.5 Lot 3 : `tts`

| Classe | Fichier | Rôle | Test |
|---|---|---|---|
| `PhraseSplitter` | `speech/phrasesplitter.{h,cpp}` | classe pure, T.140 → phrases ; partagée avec le client speech du mediaserver | `test_speech_splitter.cpp` |
| `PcmConverter` | `speech/pcmconverter.{h,cpp}` | float32 → S16LE 16 kHz, libswresample ; une entrée coupée au milieu d'un échantillon est acceptée | `test_speech_splitter.cpp` |
| `MistralHttp` | `speech/mistralhttp.{h,cpp}` | le POST libcurl commun à la synthèse et au chat | `test_speech_tts.cpp` |
| `SseParser`, `MistralSpeech` | `speech/mistralspeech.{h,cpp}` | requête bloquante, dans le `TaskPool` ; lecture SSE au fil de l'eau ; base64 → float32 | `test_speech_tts.cpp` |
| `TtsSession` | `speech/ttssession.{h,cpp}` | `text`/`flush`/`stop`, file de phrases, `say` puis PCM puis `done`, 403 non fatal | `test_speech_tts.cpp` |
| `FakeMistralHttp` | `tests/fake_mistral_http.h` | faux Mistral HTTP sur Abyss ; le texte choisit la réponse (403, 500, lente, enregistrement) | — |

Piège : l'audio d'une phrase part **sous le verrou de la session**, après
un contrôle du jeton d'annulation. C'est ce qui garantit qu'aucune trame ne
suit `stopped`. Le callback libcurl ne fait rien d'autre ; un `stop` lui
fait rendre 0, et libcurl abandonne la requête.

### 13.6 Lot 4 : `comp`

| Élément | Fichier | Rôle | Test |
|---|---|---|---|
| La consigne | `mcu/src/speech/comp_prompt.txt` | embarquée à la compilation | `test_speech_comp_reference.cpp`, hors `make check` |
| `MistralChat` | `speech/mistralchat.{h,cpp}` | une complétion de chat qui rend un objet JSON, température 0 | `test_speech_comp.cpp` |
| `CompCheck` | `speech/compcheck.{h,cpp}` | classe pure : relecture de la réponse du modèle, recherche des mots, positions UTF-16, rejet des réécritures | `test_speech_comp.cpp` |
| `CompSession` | `speech/compsession.{h,cpp}` | `check`/`checked`, une demande en cours, une en attente ; tokens comptés par `account` | `test_speech_comp.cpp` |

### 13.7 Lot 5 : livraison

- `mcumediaserver.spec` : le sous-paquet `mediaserver-speech` (§11.3).
- `install.ksh deb` : le paquet `.deb` de même contenu.
- À la racine : `speech-server.service`, `speech-config.json`,
  `speech-server.logrotate`.
- La doc exploitant : [`docs/SPEECH-SERVER.md`](../../SPEECH-SERVER.md).

Vérifié sur dev71 (AlmaLinux 9, conteneur LXC) le 2026-10-14, avec le seul
sous-paquet installé : compte `speech` créé, service non activé, refus de
démarrer sans clé, démarrage sous `speech`, `tts` et `comp` réels, `reload`
qui ajoute une voix sans redémarrer, arrêt propre, journal écrit malgré
`ProtectSystem=strict`, désinstallation propre.

### 13.8 Lot 6 : le mediaserver client

Conçu à part : [SPEC SpeechProcessor](../SPEECH-PROCESSOR/SPEC.md), plan au
§10.

## 14. Tests

Tous dans `mcu/tests/`, joués par `make check`, **sans réseau**. Un faux
Mistral local joue les réponses enregistrées par la sonde : un
`WebSocketServer` pour Realtime, un petit serveur HTTP pour le TTS et le
chat. Un changement de l'API Mistral se voit alors en lisant un seul
fichier de rejeu.

### 14.1 Squelette

- Adresse hors liste : 403 sans lecture du corps ; adresse en liste : 201 ;
  une adresse IPv4 mappée en IPv6 passe la liste IPv4.
- `AllowList` sait tester un préfixe IPv6. La configuration, elle, refuse
  toute entrée IPv6 dans `control.allow` (§6.1).
- Jeton expiré, déjà consommé, d'une autre fonction, inconnu : 403 ; `ttl`
  à 3 601 : 400 ; `account` hors alphabet ou trop long : 400 ; `account`
  présent : repris dans la réponse 201 et dans `usage.byAccount`.
- `limits.maxSessions` atteint : 429 ; `limits.idleSecs` : fermeture 1000
  après le délai.
- Connexion en IPv4 et en IPv6 sur le port de streaming.
- La clé absente empêche le démarrage ; la liste d'adresses vide, une clé
  JSON inconnue, un fichier absent aussi.
- `SIGHUP` avec une voix ajoutée : la voix sert au flux suivant, un flux
  ouvert continue ; `SIGHUP` avec un fichier invalide : rien ne change.
- La sonde : Mistral qui répond, qui refuse la clé, qui ne répond pas.

### 14.2 `asr`

- L'audio binaire arrive au faux Mistral à l'identique, dans l'ordre.
- Les morceaux reviennent au client en `text`, dans l'ordre.
- `pause` : plus rien n'atteint le faux Mistral ; `resume` reprend.
- Le faux Mistral ferme : le client reçoit 1013.
- Un relais lent ne retarde pas une autre session (non-blocage du
  réacteur).

### 14.3 `tts`

- `abc` + U+0008 + `d.` donne une phrase `abd.` au faux Mistral.
- Deux phrases : deux blocs PCM dans l'ordre, chacun entre son `say` et son
  `done` ; le PCM est en S16LE 16 kHz.
- `stop` au milieu : aucune trame binaire après `stopped`.
- Un 403 Mistral sur une phrase ne ferme pas la session.
- Une voix inconnue : 400 avant le 101.

### 14.4 `comp`

- Une faute dans `text` revient corrigée, avec sa position exacte, en
  UTF-16, accents compris.
- Un mot de `context` n'est jamais corrigé.
- Une réponse JSON mal formée, une paire introuvable ou une réécriture sont
  jetées ; la première est comptée.
- Une troisième demande remplace celle qui attend, qui reçoit `superseded`.
- La consigne, rejouée sur dix phrases de référence en français
  (`tests/fixtures/speech/comp/cases.json`), rend les corrections
  attendues. Ce test est hors `make check` : il appelle le vrai Mistral. Il
  se lance à la main avant tout changement de consigne ou de modèle :
  `MISTRAL_API_KEY_FILE=… make -C mcu check-speech-comp`.

## 15. Recette

Les scénarios qui valident le serveur en conditions réelles :

- Dans un navigateur, une page de test ouvre les trois flux avec des jetons
  demandés à une application de test : la voix du micro s'écrit, le texte
  tapé se dit, les fautes se corrigent.
- Le même scénario en `wss://` avec un certificat d'autorité connue, depuis
  une page `https://`, et en IPv6.
- Le parcours du §7.5 de bout en bout : frappe, correction proposée et
  validée, T.140, voix ; puis une correction de texte déjà dit, annoncée
  par le mediaserver.
- **L'écoute des blocs** : le même texte dit en blocs de trois mots, puis
  en phrase entière. Chaque bloc est une requête Mistral, donc une
  énonciation à part : la voix peut sonner hachée. L'écoute règle la taille
  des blocs et `tts.phraseSilenceMs`.
- Coupure de Mistral (route bloquée) pendant les trois flux : les clients
  reçoivent 1013, `/status/general` le montre, les flux rouvrent après le
  retour.
- Le coût d'une heure de recette, lu dans la console Mistral, rapproché des
  compteurs `usage` de `/status/general`.

La recette dans un appel réel, par le mediaserver, est celle de la
[SPEC SpeechProcessor](../SPEECH-PROCESSOR/SPEC.md) §12.

## 16. Questions ouvertes

1. **Les données chez Mistral** (§4.2, §9). Trois faits manquent : le
   réglage d'entraînement qui s'applique à notre compte, la durée de
   rétention, le lieu d'hébergement. Ils sont à obtenir de Mistral, puis à
   écrire dans la doc exploitant.
2. **L'installation sur Debian et Ubuntu** (§11.3). Le paquet `.deb` est
   écrit ; son installation n'est pas vérifiée.
3. **IPv6 sur le port de contrôle** (§6.1). Deux voies : un petit serveur
   HTTP qui fait lui-même son `accept()` et filtre avant de lire, ou la
   bibliothèque libmicrohttpd, dont le rappel d'acceptation reçoit
   l'adresse complète.
4. **La détection de silence** (§7.4). Les clés `asr.vad` et
   `asr.silenceMs` sont lues et sans effet. Soit le serveur les met en
   œuvre avec libfvad (mise en pause seule après un silence, reprise sur la
   voix), soit elles sont retirées.
5. **La stabilité de Voxtral Realtime** (§4.2). Les fermetures 3800 du
   2026-10-14 sont à suivre en service.
6. **La prédiction de la suite du texte** : la fonction `pred` est codée.
   Le client et l'essai réel restent à faire. Ses questions ouvertes sont
   dans la [SPEC TEXT-PREDICTION](../TEXT-PREDICTION/SPEC.md) §12.
