# La configuration en fichier TOML

> Statut : **lots 1 et 2 codés**. Restent, au lot 3, les notes de version
> du §7 et la recette d'un RPM installé.
>
> Périmètre : les deux binaires du dépôt, `mediaserver` et `speech-server`.
> **Aucune compatibilité ascendante** : l'ancienne configuration n'est plus
> lue, l'exploitant la reporte à la main dans le nouveau fichier (§7).

## 1. Objectif

Le mediaserver prend une trentaine d'options de ligne de commande, écrites dans
`OPTIONS=` (`/etc/sysconfig/mediaserver` ou `/etc/default/mediaserver`).
Cette ligne devient illisible, et le prochain chantier en ajoute encore
(NET-AUTODETECT). `speech-server` lit un fichier JSON, qui ne peut pas
porter de commentaires.

Les deux binaires lisent désormais **un fichier TOML chacun**, dans
`/etc/mediaserver/` :

| Binaire | Fichier |
|---|---|
| `mediaserver` | `/etc/mediaserver/mediaserver.toml` |
| `speech-server` | `/etc/mediaserver/speech-server.toml` |

TOML parce qu'un exploitant édite ces fichiers à la main : chaque réglage
peut y être expliqué par un commentaire, à sa place. Les sections
(`[network]`, `[rtp]`…) suivent les domaines du serveur. Les types sont
simples et sans surprise : une chaîne reste une chaîne, contrairement à YAML,
où `no` devient `false`.

## 2. Les règles communes

1. **La ligne de commande ne porte plus aucun réglage.** Elle ne garde que ce
   qui n'est pas un réglage : le chemin du fichier et les actions.

   | Argument | `mediaserver` | `speech-server` | Rôle |
   |---|---|---|---|
   | `--config <chemin>` | oui | oui | le fichier ; par défaut celui du §1 |
   | `--check` | oui | oui | valider le fichier (et la clé pour `speech-server`), puis sortir |
   | `--hwprobe` | oui | — | sonder le GPU et sortir ; le serveur se relance lui-même ainsi (`hwprobe.cpp`) |
   | `-h`, `--help` | oui | oui | l'aide, qui renvoie vers l'exemple commenté |

   Tout autre argument est une erreur : le binaire refuse de démarrer.
2. **Pas de fichier, pas de démarrage.** Un fichier absent ou illisible arrête
   le binaire avec le code 78 (`EX_CONFIG`). L'unité systemd ne le relance pas
   (`RestartPreventExitStatus=78`) : relancer ne corrige pas un fichier.
3. **Une clé absente prend sa valeur par défaut.** Un fichier vide est donc
   valide, et donne le comportement par défaut. Les défauts sont ceux des
   tableaux du §3 et du §4.
4. **Une clé inconnue est une erreur**, comme une section inconnue. Une faute
   de frappe ne doit jamais passer en silence : `prot = 8080` au lieu de
   `port = 8080` laisserait le port par défaut sans rien dire.
5. **Un type faux ou une valeur hors bornes est une erreur.** Exemples : un
   port en chaîne, `max_port` sous `min_port`, une adresse illisible.
6. **Le message d'erreur nomme le fichier, la ligne, la colonne et la clé** :

   ```
   -MCU cannot start: /etc/mediaserver/mediaserver.toml:14:1: unknown key 'websocket.porte'
   ```

   La bibliothèque donne la position de chaque clé. Une erreur de syntaxe
   TOML a la même forme.
7. **Les noms suivent l'usage TOML** : minuscules, mots séparés par `_`
   (`min_port`, `queue_expires_secs`). L'unité est dans le nom quand ce n'est
   pas évident (`_ms`, `_secs`).
8. **Les listes sont des tableaux TOML** : `internal_ip = ["10.0.0.5", "fd00::5"]`.
9. **Les secrets restent hors du fichier quand c'est possible**. La clé
   Mistral reste dans son propre fichier, comme aujourd'hui (§4). Le mot de
   passe RabbitMQ (`[moteli]`) est dans le fichier : celui-ci est alors posé
   en mode `0640`, lisible par root et le groupe du service seulement.

## 3. `mediaserver.toml`

Chaque ligne du tableau donne la clé, son défaut, et l'option qu'elle
remplace.

### `[log]`

| Clé | Défaut | Remplace | Rôle |
|---|---|---|---|
| `debug` | `false` | `-d` | journal de débogage |

`-f` (fork), `--mcu-pid` et `--mcu-log` disparaissent sans remplaçant.
systemd garde le processus en avant-plan, possède son PID, et redirige déjà
sa sortie vers `/var/log/mcu.log` (`StandardOutput=`). `--mcu-log` n'était lu
qu'avec `-f`.

### `[control]` — l'API XML-RPC

| Clé | Défaut | Remplace |
|---|---|---|
| `port` | `8080` | `--http-port` |
| `max_connections` | `15` | — (nouveau en 1.21.1) |

### `[rtmp]`

| Clé | Défaut | Remplace |
|---|---|---|
| `port` | `1935` | `--rtmp-port` |

### `[tls]` — le certificat du serveur

| Clé | Défaut | Remplace | Rôle |
|---|---|---|---|
| `cert` | `/etc/mediaserver/mcu.crt` | *(écrit en dur)* | certificat PEM du DTLS, et de `wss://` par défaut |
| `key` | `/etc/mediaserver/mcu.key` | *(écrit en dur)* | sa clé privée |

Ces deux chemins n'étaient pas réglables. Ils le deviennent, parce que le
certificat de `wss://` en hérite.

### `[websocket]`

| Clé | Défaut | Remplace | Rôle |
|---|---|---|---|
| `port` | `9090` | `--websocket-port` | |
| `host` | `""` | `--websocket-host` | nom annoncé dans les URL des endpoints ; vide : l'adresse annoncée |
| `secure` | `false` | `--websocket-secure` | `wss://` |
| `cert` | `[tls].cert` | `--websocket-cert` | certificat propre à `wss://` |
| `key` | `[tls].key` | `--websocket-key` | |

`--websocket-cert` et `--websocket-key` activaient seuls `wss://`. Ce n'est
plus le cas : `secure` décide, et lui seul. Un réglage qui en active un autre
en silence est une surprise de plus à lire dans la doc.

### `[websocket.client]` — les jambes WebSocket sortantes

| Clé | Défaut | Remplace | Rôle |
|---|---|---|---|
| `verify` | `true` | `--websocket-client-insecure` (inversé) | vérifier le certificat du pair |
| `ca` | `""` | `--websocket-client-ca` | autorité en plus du magasin système |

### `[rtp]`

| Clé | Défaut | Remplace |
|---|---|---|
| `min_port` | `49152` | `--min-rtp-port` |
| `max_port` | `65535` | `--max-rtp-port` |

### `[network]` — les profils d'adressage

| Clé | Défaut | Remplace | Rôle |
|---|---|---|---|
| `public_ip` | `[]` | `--public-ip` | au plus une adresse par famille |
| `internal_ip` | `[]` | `--internal-ip` | au plus une adresse par famille |
| `nat` | `""` | `--nat` | adresse publique v4 vue de l'extérieur, ou `"auto"` |
| `stun_server` | `"stun.l.google.com:19302"` | `--stun-server` | serveur de `nat = "auto"` |
| `default_profile` | `"publicv4"` | `--default-profile` | |

Les contrôles d'aujourd'hui ne changent pas : ils sont dans
`AddressProfiles` (`Add*`, `SetNat`, `Freeze`), qui reçoit les mêmes valeurs.
Les clés d'interface du chantier NET-AUTODETECT (`public_if`,
`public_family`…) viendront dans cette section.

`public_ip` vaut une liste, parce que l'option se répétait une fois par
famille. Deux adresses de la même famille sont une erreur.

### `[media]`

| Clé | Défaut | Remplace | Rôle |
|---|---|---|---|
| `vad_period_ms` | `5000` | `--vad-period` | période de changement d'orateur des mosaïques |
| `hwaccel` | `true` | `--no-hwaccel` (inversé) | accélération VAAPI |
| `hwprobe_timeout_secs` | `10` | `--hwprobe-timeout` | délai de la sonde GPU au démarrage |

### `[events]`

| Clé | Défaut | Remplace |
|---|---|---|
| `queue_expires_secs` | `60` | `--event-queue-expires` |

### `[speech]` — le client du speech-server

| Clé | Défaut | Remplace |
|---|---|---|
| `url` | `""` | `--speech-url` |
| `streaming_url` | `""` | `--speech-streaming-url` |
| `account` | `""` | `--speech-account` |

Les contrôles de `SpeechService::CheckConfig` ne changent pas : les deux URL
vont ensemble, `account` ne va pas sans elles.

### `[moteli]` — RabbitMQ

| Clé | Défaut | Remplace |
|---|---|---|
| `queue` | `"mcu1"` | `--rq-queue` |
| `host` | `""` | `--rq-host` (`user:passwd@host:port/vhost`) |

Dans un binaire bâti sans `MOTELI=yes`, une section `[moteli]` est une
erreur. L'exploitant qui l'écrit attend RabbitMQ, et ne l'aurait pas.

### Exemple

```toml
# /etc/mediaserver/mediaserver.toml

[control]
port = 9090

[websocket]
port = 8100

[network]
# Adresse annoncée dans le SDP. Obligatoire derrière un NAT.
public_ip = ["203.0.113.12"]
```

Le paquet livre un fichier qui porte **toutes** les clés, commentées, avec
leur valeur par défaut. L'exploitant décommente ce qu'il change.

## 4. `speech-server.toml`

Les sections et les règles du fichier JSON ne changent pas, à trois
exceptions près :

- les noms passent à l'usage TOML : `maxSessions` devient `max_sessions`,
  `idleSecs` devient `idle_secs`, etc. ;
- les voix sont un tableau de tables (`[[voices]]`), une voix par bloc ;
- le chemin de la clé Mistral entre dans le fichier (`[mistral].key_file`),
  et `--api-key-file` disparaît.

```toml
# /etc/mediaserver/speech-server.toml

[control]
listen = "0.0.0.0"
port = 9200
allow = ["127.0.0.1"]

[streaming]
listen = "::"
port = 9201
secure = false
cert = "/etc/mediaserver/mcu.crt"
key = "/etc/mediaserver/mcu.key"

[mistral]
url = "https://api.mistral.ai"
workers = 10
# key_file = "/run/speech-server/api.key"

[limits]
max_sessions = { asr = 20, tts = 20, comp = 20 }
idle_secs = 60
max_session_secs = 3600

[[voices]]
alias = "fr-homme"
lang = "fr"
voice_id = "en_paul_neutral"

[tts]
model = "voxtral-mini-tts-2603"
phrase_silence_ms = 1500

[asr]
model = "voxtral-mini-transcribe-realtime-2602"
vad = false
silence_ms = 1500
pause_close_secs = 30

[comp]
model = "mistral-small-latest"
```

**La clé Mistral** se cherche dans cet ordre :

1. `$CREDENTIALS_DIRECTORY/mistral-api-key`, quand systemd fournit un
   credential (variante chiffrée, `docs/SPEECH-SERVER.md` §3) ;
2. sinon `[mistral].key_file`, par défaut `/run/speech-server/api.key`, la
   copie que pose l'unité avant chaque démarrage.

Les contrôles du fichier de clé ne changent pas (lisible par son
propriétaire seul, non vide).

**Le rechargement** (`SIGHUP`, `systemctl reload`) ne change pas : il relit
le fichier TOML, l'applique s'il est valide, et garde l'ancienne
configuration sinon. Les clés qui demandent un redémarrage restent les
mêmes (`NeedsRestartToApply`).

Le mediaserver, lui, ne recharge rien : presque tous ses réglages (ports,
adresses, TLS) sont figés au démarrage. Le prévoir serait spéculatif.

## 5. Comment c'est construit

- **La bibliothèque** : toml++ (`tomlplusplus-devel` 3.4, EPEL 9), utilisée en
  **en-têtes seuls**. Elle est donc une dépendance de construction, pas
  d'exécution, pour les deux paquets. Elle donne la ligne et la colonne de
  chaque nœud, ce qu'exige la règle 6 du §2. Côté Debian et Ubuntu, le paquet
  `libtomlplusplus-dev` existe, mais sa version reste **à vérifier** sur
  chaque distribution visée (il faut la 3.x).
- **Un lecteur commun aux deux binaires** (`mcu/src/configfile.{h,cpp}`). Il
  fait ce que les deux font pareil : ouvrir et analyser le fichier, refuser
  les clés et les sections inconnues, lire une clé typée avec ses bornes, et
  former le message d'erreur du §2. `SpeechConfig` (speech-server) et
  `MediaserverConfig` (mediaserver) ne décrivent plus que leurs clés.
- **Une configuration est une structure immuable**, lue une fois : c'est déjà
  le cas de `SpeechConfig`. `MediaserverConfig` remplace les variables locales
  de `main()` ; `main()` passe ses valeurs aux services comme aujourd'hui.
- **Les tests lisent des textes TOML écrits à la main**, sans fichier ni
  binaire, comme `test_speech_config.cpp` aujourd'hui : clé inconnue, type
  faux, bornes, position de l'erreur, défauts d'un fichier vide.
- nlohmann reste lié : le protocole de speech-server est en JSON. Seule la
  configuration change de format.

## 6. Ce qui change autour

| Élément | Changement |
|---|---|
| `mediaserver.service` | `ExecStart=/opt/ives/bin/mediaserver --config /etc/mediaserver/mediaserver.toml` ; plus d'`EnvironmentFile=` ; `RestartPreventExitStatus=78` |
| `speech-server.service` | le chemin `.toml` dans `ExecStart=` et `ExecReload=` |
| `mediaserver.sysconfig` | supprimé ; remplacé par `mediaserver.toml`, l'exemple commenté complet |
| `speech-config.json` | remplacé par `speech-server.toml` |
| `mcumediaserver.spec` | `%config(noreplace)` des deux `.toml` ; plus de `/etc/sysconfig/mediaserver` ; `BuildRequires: tomlplusplus-devel` |
| `install.ksh` | `prereq` (`tomlplusplus-devel` / `libtomlplusplus-dev`) ; paquets `.deb` : plus de `/etc/default/mediaserver`, les deux `.toml` posés par `postinst` (`config_noreplace`, l'équivalent de `%config(noreplace)`) |
| tests | les tests qui écrivent une configuration JSON de speech-server l'écrivent en TOML ; ceux qui lancent les binaires passent `--config` |
| `README.md`, `CLAUDE.md` | le lancement et la configuration ; `CLAUDE.md` cite aujourd'hui `/etc/sysconfig/mediaserver` (`OPTIONS=`) |
| `docs/NETWORK-CONFIGURATION.md` | chaque cas écrit en TOML ; le tableau des options devient celui des clés |
| `docs/SPEECH-SERVER.md` | la configuration en TOML, la clé Mistral |
| les autres docs qui citent une option | `status-http.md`, `JSR-309-API.md`, `MCU-API.md`, les recettes de `docs/maintenance/` |

## 7. La mise à jour d'un serveur installé

Il n'y a pas de conversion automatique.

- **RPM** : `/etc/sysconfig/mediaserver` n'appartient plus au paquet. Modifié
  par l'exploitant, il est gardé tel quel (`.rpmsave`), et n'est plus lu.
- **Debian** : `/etc/default/mediaserver` est gardé, et n'est plus lu.
- **speech-server** : `speech-config.json` est gardé, et n'est plus lu.
- Les nouveaux fichiers arrivent avec leurs défauts. **Un serveur mis à jour
  sans report démarre donc avec la configuration par défaut**, ce qui veut
  souvent dire sans son adresse publique.

Les notes de version portent donc, en tête :

- l'avertissement ci-dessus ;
- la **table de correspondance** « option → clé » des deux binaires (celle du
  §3, et pour speech-server l'ancien nom JSON → le nouveau nom TOML) ;
- un exemple de report : une ligne `OPTIONS=` réelle et le fichier TOML qui
  lui correspond.

## 8. Plan

| Lot | Contenu | Condition de fin |
|---|---|---|
| 1 | Le lecteur commun ; `speech-server` en TOML (`SpeechConfig`, `speechmain.cpp`, l'exemple, l'unité, ses tests) | `make check` vert ; `speech-server --check` sur l'exemple livré |
| 2 | `MediaserverConfig` ; `main.cpp` sans options ; l'exemple commenté ; l'unité ; ses tests | `make check` vert ; démarrage réel sur l'exemple, et refus sur une clé inconnue |
| 3 | Paquets (spec, `install.ksh`, `.deb`) et docs du §6 ; notes de version du §7 | RPM installé sur AlmaLinux 9 : les deux services démarrent sur leurs fichiers |

Le lot 1 commence par speech-server parce qu'il a déjà le motif cherché
(structure immuable, clé inconnue refusée, tests sur du texte). Le lecteur
commun s'y éprouve sur une configuration qui existe, avant de servir à la
trentaine de réglages du mediaserver.
