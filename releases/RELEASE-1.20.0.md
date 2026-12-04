# Medooze mediaserver 1.20.0

Le mediaserver et speech-server lisent chacun un fichier TOML commenté. La ligne de commande ne porte plus aucun réglage. speech-server propose la suite d'un texte en cours de frappe : c'est la fonction `pred`, coupée par défaut.

## Mise à jour : à lire avant d'installer

> ⚠️ **L'ancienne configuration n'est plus lue, et rien ne la convertit.** Un serveur mis à jour sans report démarre avec la configuration par défaut. Le plus souvent, il démarre donc **sans son adresse publique** : les appels s'établissent, mais aucun média ne passe.

Les deux nouveaux fichiers :

| Binaire | Fichier lu | Fichier qui n'est plus lu |
|---|---|---|
| `mediaserver` | `/etc/mediaserver/mediaserver.toml` | `/etc/sysconfig/mediaserver` (RPM), `/etc/default/mediaserver` (Debian) |
| `speech-server` | `/etc/mediaserver/speech-server.toml` | `/etc/mediaserver/speech-config.json` |

Ce que devient l'ancien fichier :

- **RPM** : `/etc/sysconfig/mediaserver` et `speech-config.json` n'appartiennent plus au paquet. Un fichier modifié est renommé en `.rpmsave`. Un fichier jamais modifié est supprimé ;
- **Debian** : les deux fichiers restent en place, et ne sont plus lus.

La procédure, pour chaque serveur :

1. Avant la mise à jour, noter la ligne `OPTIONS=` de `/etc/sysconfig/mediaserver` (ou `/etc/default/mediaserver`), et copier `speech-config.json`.
2. Installer les paquets.
3. Reporter chaque option dans `/etc/mediaserver/mediaserver.toml`, avec la table ci-dessous. Le fichier livré porte toutes les clés en commentaire, avec leur valeur par défaut : retirer le `#` devant la clé et changer la valeur.
4. Reporter `speech-config.json` dans `/etc/mediaserver/speech-server.toml`.
5. Vérifier les deux fichiers :

   ```sh
   /opt/ives/bin/mediaserver --config /etc/mediaserver/mediaserver.toml --check
   /opt/ives/bin/speech-server --config /etc/mediaserver/speech-server.toml --check
   ```

6. Redémarrer : `systemctl restart mediaserver speech-server`.

Un fichier invalide empêche le démarrage. Exemples : une clé inconnue, un type faux, une valeur hors bornes. Le message donne le fichier, la ligne et la colonne :

```
-MCU cannot start: /etc/mediaserver/mediaserver.toml:14:1: unknown key 'websocket.porte'
```

Le binaire sort alors avec le code 78, et systemd ne le relance pas : il faut corriger le fichier.

## mediaserver : chaque option devient une clé

La ligne de commande garde seulement `--config <fichier>`, `--check`, `--hwprobe` et `-h` / `--help`. Tout autre argument arrête le binaire, avec le code 64. L'unité systemd lance `mediaserver --config /etc/mediaserver/mediaserver.toml`.

| Option | Section | Clé | Défaut |
|---|---|---|---|
| `-d` | `[log]` | `debug = true` | `false` |
| `--http-port` | `[control]` | `port` | `8080` |
| `--rtmp-port` | `[rtmp]` | `port` | `1935` |
| *(écrit en dur)* | `[tls]` | `cert`, `key` | `/etc/mediaserver/mcu.crt`, `/etc/mediaserver/mcu.key` |
| `--websocket-port` | `[websocket]` | `port` | `9090` |
| `--websocket-host` | `[websocket]` | `host` | `""` |
| `--websocket-secure` | `[websocket]` | `secure = true` | `false` |
| `--websocket-cert`, `--websocket-key` | `[websocket]` | `cert`, `key` | ceux de `[tls]` |
| `--websocket-client-insecure` | `[websocket.client]` | `verify = false` | `true` |
| `--websocket-client-ca` | `[websocket.client]` | `ca` | `""` |
| `--min-rtp-port`, `--max-rtp-port` | `[rtp]` | `min_port`, `max_port` | `49152`, `65535` |
| `--public-ip` (une fois par famille) | `[network]` | `public_ip = ["…", "…"]` | `[]` |
| `--internal-ip` (une fois par famille) | `[network]` | `internal_ip = ["…"]` | `[]` |
| `--nat` | `[network]` | `nat` | `""` |
| `--stun-server` | `[network]` | `stun_server` | `"stun.l.google.com:19302"` |
| `--default-profile` | `[network]` | `default_profile` | `"publicv4"` |
| `--vad-period` | `[media]` | `vad_period_ms` | `5000` |
| `--no-hwaccel` | `[media]` | `hwaccel = false` | `true` |
| `--hwprobe-timeout` | `[media]` | `hwprobe_timeout_secs` | `10` |
| `--event-queue-expires` | `[events]` | `queue_expires_secs` | `60` |
| `--speech-url` | `[speech]` | `url` | `""` |
| `--speech-streaming-url` | `[speech]` | `streaming_url` | `""` |
| `--speech-account` | `[speech]` | `account` | `""` |
| `--rq-queue`, `--rq-host` | `[moteli]` | `queue`, `host` | `"mcu1"`, `""` |

Quatre changements de comportement accompagnent la table :

- **`-f`, `--mcu-log` et `--mcu-pid` disparaissent** sans remplaçant. systemd garde le processus au premier plan, possède son PID, et écrit déjà sa sortie dans `/var/log/mcu.log` ;
- **seule la clé `secure` active `wss://`.** Donner un certificat à `[websocket]` ne l'active plus ;
- **les bornes sont contrôlées au démarrage.** `rtp.min_port` vaut au moins 1024, et la plage compte au moins 50 ports. Une valeur hors bornes empêche le démarrage : elle n'est plus corrigée en silence ;
- **une section `[moteli]` est une erreur** dans un binaire bâti sans `MOTELI=yes`.

### Exemple de report

L'ancienne ligne :

```sh
OPTIONS="--http-port 9090 --websocket-port 8100 --public-ip 203.0.113.12 --speech-url http://speech.example.net:9200 --speech-streaming-url wss://speech.example.net:9201"
```

Le fichier TOML qui lui correspond :

```toml
# /etc/mediaserver/mediaserver.toml

[control]
port = 9090

[websocket]
port = 8100

[network]
public_ip = ["203.0.113.12"]

[speech]
url = "http://speech.example.net:9200"
streaming_url = "wss://speech.example.net:9201"
```

## speech-server : les clés passent en snake_case

La ligne de commande garde seulement `--config <chemin>`, `--check` et `-h` / `--help`. Tout autre argument arrête le binaire, avec le code 2.

Les sections et les contrôles ne changent pas. Les noms changent :

| Clé JSON | Clé TOML |
|---|---|
| `mistral.probeSecs` | `mistral.probe_secs` |
| `limits.maxSessions` | `limits.max_sessions` |
| `limits.idleSecs` | `limits.idle_secs` |
| `limits.maxSessionSecs` | `limits.max_session_secs` |
| `voices[]` | un bloc `[[voices]]` par voix |
| `voices[].voiceId` | `voice_id` |
| `tts.phraseSilenceMs` | `tts.phrase_silence_ms` |
| `asr.silenceMs` | `asr.silence_ms` |
| `asr.pauseCloseSecs` | `asr.pause_close_secs` |
| option `--api-key-file` | `mistral.key_file` |

Les autres clés gardent leur nom : `control.*`, `streaming.*`, `mistral.url`, `mistral.workers`, `tts.model`, `asr.model`, `asr.vad`, `comp.model`, `pred.model`.

La clé Mistral se cherche dans cet ordre :

1. `$CREDENTIALS_DIRECTORY/mistral-api-key`, quand systemd fournit un credential ;
2. sinon `[mistral] key_file`, par défaut `/run/speech-server/api.key`. C'est la copie que l'unité pose avant chaque démarrage, depuis `/etc/mediaserver/speech-api.key`.

La clé elle-même reste dans `/etc/mediaserver/speech-api.key` : la mise à jour n'y touche pas.

### Exemple de report

L'ancien JSON :

```json
{
  "control": { "allow": ["10.0.0.0/8"] },
  "limits": { "maxSessions": { "asr": 40, "tts": 40, "comp": 20, "pred": 0 }, "idleSecs": 120 },
  "voices": [
    { "alias": "fr-homme", "lang": "fr", "voiceId": "en_paul_neutral" },
    { "alias": "fr-voix-deborah", "lang": "fr", "voiceId": "<identifiant Mistral>" }
  ]
}
```

Le fichier TOML qui lui correspond :

```toml
# /etc/mediaserver/speech-server.toml

[control]
allow = ["10.0.0.0/8"]

[limits]
max_sessions = { asr = 40, tts = 40, comp = 20, pred = 0 }
idle_secs = 120

[[voices]]
alias = "fr-homme"
lang = "fr"
voice_id = "en_paul_neutral"

[[voices]]
alias = "fr-voix-deborah"
lang = "fr"
voice_id = "<identifiant Mistral>"
```

Le rechargement ne change pas. `systemctl reload speech-server` relit le fichier. Il l'applique s'il est valide, et garde l'ancienne configuration sinon.

## mediaserver : contrôle de la connectivité publique (release 2)

La release 2 (`1.20.0-2`) ajoute un contrôle régulier des adresses publiques.

- **Désactivé par défaut**. On l'active avec `[network] stun_check_secs`, par exemple `60` ;
- à chaque tour, le serveur ouvre une session RTP sur `publicv4` et sur `publicv6`, s'ils sont disponibles. Il envoie une requête STUN à `[network] stun_server` ;
- `/status/general` publie le résultat dans `network.publicConnectivity`. Pour chaque profil, l'état vaut `ok`, `unreachable`, `address-mismatch`, `port-translated`, `no-stun-server` ou `error` ;
- `stun_server` vaut par défaut un serveur public de Google. Activer le contrôle sans changer cette clé envoie une requête à Google à chaque tour.

Détail des états : `docs/reference/status-http.md` §3.10.

## speech-server : prédiction de texte (`pred`)

`pred` est la quatrième fonction de speech-server. Elle propose la suite de la phrase à une personne qui tape pendant un appel. Elle s'appuie sur le texte en cours de frappe et sur les derniers tours du dialogue.

- **Coupée par défaut** : `limits.max_sessions.pred` vaut `0`. Une fois activée, chaque demande envoie chez Mistral AI le texte en cours de frappe et les dernières paroles de l'interlocuteur. Une demande coûte environ 600 tokens. L'application doit en informer l'utilisateur ;
- le client envoie `predict` et reçoit `predicted` : de 0 à 4 suggestions de 1 à 5 mots, plus `replace`, le nombre de caractères à retirer avant d'insérer la suggestion. Comme `comp`, la fonction est sans état ;
- un mot suivi d'une ponctuation collée est gardé devant la suite. Après « Bonjour, », le serveur propose par exemple « Bonjour, je voudrais » ;
- `/status/general` publie `sessions.pred`, `backend.pred` et `usage.predTokens`.

Contrat client complet : `docs/SPEECH-SERVER.md` §8.6.

## Autres changements

- Les messages de démarrage nomment les clés. Exemple : `network.nat = "auto" requires network.public_ip = [...]`
- Dans `/status/general` du mediaserver, la raison d'indisponibilité de la parole devient `speech-server not configured ([speech] url)`. Un contrôleur qui compare ce texte doit être mis à jour
- **Build** : `tomlplusplus-devel` (EPEL, version 3.x) devient une dépendance de construction des deux paquets, installée par `./install.ksh prereq`. Ce sont des en-têtes seuls : rien de plus à l'exécution. Sur Debian et Ubuntu, le paquet est `libtomlplusplus-dev`

Documentation mise à jour : `README.md`, `docs/NETWORK-CONFIGURATION.md`, `docs/SPEECH-SERVER.md`, `docs/JSR-309-API.md`, `docs/MCU-API.md`, `docs/reference/status-http.md`. Conception : `docs/conception/CONFIG-TOML/SPEC.md`.

# Limitations

- Aucune conversion automatique de l'ancienne configuration : le report se fait à la main (voir plus haut)
- `pred` n'a pas encore été essayée avec de vrais utilisateurs. La latence mesurée est de 0,8 s en médiane
- Le mediaserver ne relit pas son fichier en marche : une modification demande `systemctl restart mediaserver`
