# speech-server : guide de l'exploitant

`speech-server` rend quatre services, calculés en ligne par Mistral AI :

| Fonction | Ce qu'elle fait |
|---|---|
| `asr` | transforme la voix en texte, au fil de la parole |
| `tts` | transforme le texte en voix, au fil de la frappe |
| `comp` | corrige l'orthographe et la grammaire d'un texte avant qu'il soit dit |
| `pred` | propose la suite d'un texte en cours de frappe. **Coupée par défaut** ([§8.6](#86-pred--proposer-la-suite-du-texte)) |

Le serveur ne porte aucun modèle. Il tient les connexions, vérifie les
jetons, convertit les formats audio et compte la consommation. Il est livré
dans un paquet à part, `mediaserver-speech`, qui ne dépend pas du
mediaserver : il s'installe sur la même machine ou sur une machine dédiée.

Ce document s'adresse à l'exploitant et au développeur d'application
cliente. Le choix de Mistral est expliqué dans
[l'ADR 005](architecture/adr-005-speech-server-mistral-en-ligne.md) ; la
construction depuis les sources, dans le [README](../README.md).

Sommaire :

1. [Avant d'installer](#1-avant-dinstaller)
2. [Installer](#2-installer)
3. [Poser la clé Mistral](#3-poser-la-clé-mistral)
4. [Configurer](#4-configurer)
5. [Démarrer, recharger, arrêter](#5-démarrer-recharger-arrêter)
6. [Réseau et pare-feu](#6-réseau-et-pare-feu)
7. [API de contrôle](#7-api-de-contrôle-http)
8. [API de streaming](#8-api-de-streaming-websocket)
9. [Surveiller](#9-surveiller)
10. [Dépannage](#10-dépannage)
11. [Désinstaller](#11-désinstaller)

---

## 1. Avant d'installer

- **Un compte Mistral AI et une clé d'API.** Une seule clé par serveur ;
  toute la consommation passe par elle.
- **Un accès sortant HTTPS** (port 443) vers `api.mistral.ai`, en IPv4 ou
  IPv6.
- **Un certificat TLS reconnu par les navigateurs** pour le nom DNS sous
  lequel les pages joindront le serveur (Let's Encrypt, ou l'autorité
  interne déployée sur les postes). Un certificat auto-signé est refusé par
  les navigateurs, sans recours possible.
- **Les données quittent l'infrastructure.** La voix et le texte partent
  chez Mistral AI, sous-traitant au sens du RGPD. Avant toute mise en
  service, vérifier dans le compte et le contrat Mistral : si les données
  servent à entraîner les modèles (réglage du compte), leur durée de
  rétention et leur lieu d'hébergement. Informer les utilisateurs.
- **La synthèse vocale reste en ligne.** Les poids du modèle de synthèse
  de Mistral sont sous licence non commerciale : aucune synthèse locale
  n'est possible sans licence négociée.
- **Les voix.** Seules des voix fournies par Mistral, ou des voix clonées
  avec le consentement écrit de la personne, peuvent être déclarées.
- **Le service temps réel de Mistral peut être instable.** Le 2026-10-14,
  6 sessions `asr` sur 8 ont été fermées par Mistral. Le client reçoit
  alors le code de fermeture 1013 (« réessayer plus tard »), et
  `/status/general` montre l'échec.

Systèmes pris en charge : AlmaLinux 9 (paquet RPM), Debian et Ubuntu
(paquet .deb, systemd 247 ou plus). L'installation .deb n'a pas encore été
vérifiée sur une machine réelle.

## 2. Installer

AlmaLinux 9 :

```sh
dnf install ./mediaserver-speech-1.19.0-1.ives.el9.x86_64.rpm
```

Debian ou Ubuntu :

```sh
apt install ./mediaserver-speech_1.19.0_amd64.deb
```

Le paquet installe :

| Élément | Rôle |
|---|---|
| `/opt/ives/bin/speech-server` | le binaire |
| `/etc/mediaserver/speech-server.toml` | la configuration, en mode `0640` (root, groupe `speech`), conservée lors des mises à jour |
| unité `speech-server.service` | le service systemd |
| compte système `speech` | le compte sous lequel le service tourne |
| `/var/log/speech-server.log` | le journal (créé au premier démarrage) |
| `/etc/logrotate.d/speech-server` | la rotation du journal, conservée lors des mises à jour |

Le paquet ne livre **aucun fichier de clé**, et le service **n'est pas
activé** : sans clé Mistral, il refuse de démarrer. À l'installation, le
paquet signale ce qui reste à faire :

- `No Mistral key yet` : la clé n'est pas posée, il affiche la commande (§3) ;
- `WARNING: … must belong to root, mode 0600` : la clé est posée, mais
  d'autres que root peuvent la lire ;
- `Installation on LXC detected` : simple information, rien à faire de plus
  (§3.3).

Fabriquer le paquet depuis les sources (machine de build) :

```sh
./install.ksh rpm nosign     # produit aussi mediaserver-speech-*.rpm
```

## 3. Poser la clé Mistral

La clé n'apparaît jamais dans la configuration, sur la ligne de commande ni
dans l'environnement. Avant chaque démarrage, l'unité la copie, en root,
dans `/run/speech-server/api.key` : un répertoire en mémoire réservé au
compte `speech`, qui disparaît à l'arrêt. Le service la garde en mémoire
sans l'écrire nulle part.

Choisir **une** des deux variantes ci-dessous. Dans les exemples, `$KEY`
contient la clé ; la saisir plutôt par `read -rs KEY` que dans l'historique
du shell.

### 3.1 Variante simple : la clé en clair, lisible par root seul

```sh
install -m 0600 -o root -g root /dev/stdin /etc/mediaserver/speech-api.key <<< "$KEY"
```

C'est la variante attendue par l'unité livrée : rien d'autre à faire, sur
une machine physique, une VM ou un conteneur LXC.

### 3.2 Variante chiffrée : la clé liée à la machine

> **Pas en conteneur LXC** : `systemd-creds` ne peut rien y chiffrer. Voir §3.3.

La clé est chiffrée par `systemd-creds`, avec le TPM s'il existe, sinon avec
la clé d'hôte de systemd. Une copie du fichier hors de la machine
(sauvegarde, image) est illisible. Demande systemd 250 ou plus (AlmaLinux 9,
Debian 12).

```sh
systemd-creds encrypt --name=mistral-api-key - /etc/mediaserver/speech-api.cred <<< "$KEY"
mkdir -p /etc/systemd/system/speech-server.service.d
cat > /etc/systemd/system/speech-server.service.d/key.conf <<'EOF'
[Service]
LoadCredentialEncrypted=mistral-api-key:/etc/mediaserver/speech-api.cred
EOF
systemctl daemon-reload
```

Le service préfère alors la clé déchiffrée par systemd
(`$CREDENTIALS_DIRECTORY`) à la copie de §3.1. Ne pas laisser de clé en
clair dans `/etc/mediaserver/speech-api.key` : elle serait encore copiée,
et la protection serait perdue.

Deux règles :

- ne jamais sauvegarder la clé d'hôte (`/var/lib/systemd/credential.secret`)
  avec le fichier chiffré ;
- après une réinstallation de la machine, rechiffrer la clé.

### 3.3 Conteneur LXC (Proxmox)

La variante 3.1 fonctionne telle quelle. L'unité n'utilise pas
`LoadCredential=` justement parce que, dans un conteneur LXC, l'hôte le
vide pour tous les services
(`/run/systemd/system/service.d/zzz-lxc-service.conf`). Le paquet signale
le conteneur à l'installation (« Installation on LXC detected ») sans rien
écrire.

La variante 3.2 n'est pas disponible : pour une clé chiffrée sur disque,
utiliser une VM avec TPM virtuel plutôt qu'un conteneur.

Un drop-in `lxc-key.conf` posé à la main avec une version précédente de
cette documentation n'est plus utile. Il fonctionne toujours, mais peut
être retiré :

```sh
rm /etc/systemd/system/speech-server.service.d/lxc-key.conf
systemctl daemon-reload
```

### 3.4 Changer de clé

1. Créer une seconde clé dans la console Mistral.
2. Remplacer le fichier (ou le rechiffrer), comme à la pose.
3. `systemctl restart speech-server` — un `reload` ne suffit pas : la clé
   n'est lue qu'au démarrage. Les flux en cours sont coupés quelques
   secondes.
4. Révoquer l'ancienne clé dans la console Mistral.

## 4. Configurer

### 4.1 Le fichier

La configuration est le fichier TOML `/etc/mediaserver/speech-server.toml`.
Les noms de clés sont en minuscules, avec des mots séparés par `_`
(`idle_secs`). Une clé absente prend sa valeur par défaut. Une clé
**inconnue est une erreur** : une faute de frappe empêche le démarrage au
lieu de passer en silence. Un type faux ou une valeur hors bornes est aussi
une erreur.

Le message d'erreur donne le fichier, la ligne et la colonne. Exemple :

```
-speech-server: /etc/mediaserver/speech-server.toml:9:1: unknown key 'mistral.typo'
```

Le fichier livré, sans ses commentaires :

```toml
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
#probe_secs = 30
#key_file = "/run/speech-server/api.key"

[limits]
max_sessions = { asr = 20, tts = 20, comp = 20, pred = 0 }
idle_secs = 60
max_session_secs = 3600

[[voices]]
alias = "fr-homme"
lang = "fr"
voice_id = "en_paul_neutral"

[tts]
model = "voxtral-mini-tts-3-0"
phrase_silence_ms = 1500

[asr]
model = "voxtral-mini-transcribe-realtime-3-0"
vad = false
silence_ms = 1500
pause_close_secs = 30

[comp]
model = "mistral-small-latest"

[pred]
model = "mistral-small-latest"
```

### 4.2 Référence des clés

**`control`** — le port de contrôle (HTTP, IPv4 seulement), où les serveurs
d'application demandent des jetons.

| Clé | Défaut | Valeurs | Rôle |
|---|---|---|---|
| `control.listen` | `0.0.0.0` | adresse IPv4 | adresse d'écoute. Une adresse IPv6 est refusée |
| `control.port` | `9200` | 1 à 65535 | port d'écoute ; doit différer de `streaming.port` |
| `control.allow` | — (**obligatoire**) | liste non vide d'adresses IPv4 ou de préfixes CIDR IPv4 (`10.0.0.0/8`) | qui peut joindre le port de contrôle, `/status/general` compris. Y mettre le serveur d'application et le mediaserver. Une liste vide ou une entrée IPv6 empêche le démarrage |

**`streaming`** — le port WebSocket, joint par les navigateurs et le
mediaserver.

| Clé | Défaut | Valeurs | Rôle |
|---|---|---|---|
| `streaming.listen` | `::` | adresse IPv4 ou IPv6 | adresse d'écoute ; `::` sert IPv4 et IPv6 |
| `streaming.port` | `9201` | 1 à 65535 | port d'écoute |
| `streaming.secure` | `false` | `true`/`false` | `true` : `wss://` (TLS). **Obligatoire en production** : une page `https://` ne peut ouvrir qu'un `wss://` |
| `streaming.cert` | `/etc/mediaserver/mcu.crt` | chemin | certificat TLS (PEM). Le défaut, auto-signé, ne sert qu'aux essais : les navigateurs le refusent |
| `streaming.key` | `/etc/mediaserver/mcu.key` | chemin | clé privée du certificat (PEM), lisible par le compte `speech` |

**`mistral`** — l'accès au fournisseur.

| Clé | Défaut | Valeurs | Rôle |
|---|---|---|---|
| `mistral.url` | `https://api.mistral.ai` | URL `https://` ou `http://` | base des appels ; à changer seulement pour passer par un relais |
| `mistral.probe_secs` | `30` | 0 à 3600 | période de la sonde de Mistral, en secondes : un `GET /v1/models` avec la clé. `0` coupe la sonde, et `backend.mistral.state` reste `unknown`. Voir [§9.2](#92-statusgeneral) |
| `mistral.workers` | `10` | 1 à 64 | nombre d'appels Mistral simultanés (ouvertures `asr`, phrases `tts`, demandes `comp` et `pred`). Au-delà, les demandes attendent leur tour : augmenter si plus de `workers` flux `tts` parlent en même temps |
| `mistral.key_file` | `/run/speech-server/api.key` | chemin | le fichier de la clé Mistral, lu quand systemd ne fournit pas de credential. Le défaut est la copie que l'unité pose avant chaque démarrage. Voir [§4.4](#44-ligne-de-commande) |

**`limits`** — les bornes, qui bornent aussi la dépense.

| Clé | Défaut | Valeurs | Rôle |
|---|---|---|---|
| `limits.max_sessions.asr` / `.tts` / `.comp` | `20` | 0 à 100000 | flux ouverts au plus, par fonction ; au-delà, l'ouverture reçoit 429. `0` désactive la fonction |
| `limits.max_sessions.pred` | `0` | 0 à 100000 | même rôle pour `pred`. Le défaut `0` laisse la fonction coupée : pour l'activer, donner une borne. Lire d'abord [§8.6](#86-pred--proposer-la-suite-du-texte) : chaque texte en cours de frappe part chez Mistral |
| `limits.idle_secs` | `60` | 1 à 86400 | un flux sans message du client pendant ce délai est fermé |
| `limits.max_session_secs` | `3600` | 1 à 86400 | durée maximale d'un flux |

**`voices`** — les voix de synthèse proposées aux clients `tts`. Un bloc
`[[voices]]` par voix, avec ces champs :

| Champ | Valeurs | Rôle |
|---|---|---|
| `alias` | `[A-Za-z0-9._-]`, unique | le nom que le client demande (`voice=`) |
| `lang` | code de langue court (`fr`, `en`) | la langue de la voix ; la première voix d'une langue est celle par défaut |
| `voice_id` | identifiant Mistral | la voix chez Mistral. N'est jamais demandé par un client |

L'alias d'une voix clonée ne porte jamais le nom de la personne. Si elle
retire son accord : supprimer la voix dans le compte Mistral, retirer son
bloc, puis `reload`. Un client qui la demande reçoit alors 400.

Sans aucune voix, les flux `tts` reçoivent 503. L'exemple livré utilise
`en_paul_neutral`, une voix anglaise de Mistral qui prononce le français, en
attendant la voix française d'IVèS.

**`tts`, `asr`, `comp`, `pred`** — réglages par fonction.

| Clé | Défaut | Valeurs | Rôle |
|---|---|---|---|
| `tts.model` | `voxtral-mini-tts-3-0` | modèle Mistral | modèle de synthèse |
| `tts.phrase_silence_ms` | `1500` | 0 à 60000 | silence de frappe après lequel le texte accumulé part en synthèse |
| `asr.model` | `voxtral-mini-transcribe-realtime-3-0` | modèle Mistral | modèle de reconnaissance temps réel |
| `asr.pause_close_secs` | `30` | 1 à 55 | durée de pause après laquelle la session Mistral est fermée, puis rouverte à la reprise |
| `asr.vad`, `asr.silence_ms` | `false`, `1500` | — | réservés : acceptés, sans effet dans cette version |
| `comp.model` | `mistral-small-latest` | modèle Mistral | modèle de correction |
| `pred.model` | `mistral-small-latest` | modèle Mistral | modèle de prédiction |

Pour `comp` et `pred`, ne pas utiliser `ministral-8b` : il ne suit pas la
consigne.

Un flux garde le modèle en vigueur à son ouverture.

**Piège.** Le fichier refuse toute clé inconnue. Un fichier qui porte
`[pred]` ou `limits.max_sessions.pred` empêche donc de démarrer un
`speech-server` plus ancien, qui ne connaît pas cette fonction. À retirer
avant de revenir à une version antérieure.

### 4.3 Vérifier la configuration

```sh
/opt/ives/bin/speech-server --config /etc/mediaserver/speech-server.toml --check
```

La commande lit le fichier et la clé, dit ce qui ne va pas, et sort sans
ouvrir de port. Elle lit la clé : la lancer en root.

### 4.4 Ligne de commande

```
speech-server [--config <chemin>] [--check] [-h|--help]
```

| Option | Défaut | Rôle |
|---|---|---|
| `--config <chemin>` | `/etc/mediaserver/speech-server.toml` | le fichier de configuration |
| `--check` | — | valide la configuration et la clé, puis sort |
| `-h`, `--help` | — | affiche l'aide |

La ligne de commande ne porte aucun réglage : tous les réglages sont dans
le fichier. Tout autre argument est refusé, avec le code de sortie 2.

Le service cherche la clé Mistral dans cet ordre :

1. `$CREDENTIALS_DIRECTORY/mistral-api-key`, quand systemd fournit un
   credential (variante chiffrée, [§3.2](#32-variante-chiffrée--la-clé-liée-à-la-machine)) ;
2. sinon le fichier `mistral.key_file`, par défaut
   `/run/speech-server/api.key`.

## 5. Démarrer, recharger, arrêter

```sh
systemctl enable --now speech-server     # démarrer, et à chaque démarrage de la machine
systemctl reload speech-server           # vérifier puis relire la configuration (SIGHUP)
systemctl restart speech-server          # redémarrer (nouvelle clé, ports, TLS)
systemctl stop speech-server             # arrêter
```

**Au démarrage**, le service refuse de démarrer, avec la cause dans le
journal, si : le fichier est absent ou n'est pas du TOML valide ; une clé
est inconnue, du mauvais type ou hors bornes ; `control.allow` est vide ou contient une
entrée IPv6 ; `control.listen` est une adresse IPv6 ; les deux ports sont
égaux ; la clé Mistral est absente ou lisible par d'autres que son
propriétaire. Il sort alors avec le code 78, et systemd **ne le relance
pas** (`RestartPreventExitStatus=78`) : `systemctl status` affiche
`status=78`, et il faut corriger puis `systemctl start`.

**Au rechargement**, s'appliquent sans couper les flux : `control.allow`,
`limits`, `voices`, `tts`, `asr`, `comp`, `pred`. Les flux déjà ouverts gardent
leurs réglages d'ouverture. Demandent un redémarrage : `control.listen`,
`control.port`, `streaming.*`, `mistral.*` — le journal signale un tel
changement en attente. Un fichier invalide au rechargement est **ignoré en
entier** et la configuration en cours reste : `systemctl reload` vérifie
le fichier avant d'envoyer le signal (`--check`), **échoue** et affiche la
cause.

**À l'arrêt** (`SIGTERM`), les flux sont fermés avec le code 1001, puis les
sessions Mistral, en moins de 15 s. systemd redémarre le service s'il
s'arrête sur une autre erreur (port déjà pris, plantage).

L'unité interdit les core dumps, parce que la clé Mistral est en mémoire.
Elle rend aussi `/home` illisible : `streaming.cert` et `streaming.key`
doivent être ailleurs.

## 6. Réseau et pare-feu

| Flux | Port | Protocole | Qui |
|---|---|---|---|
| entrant | 9200 (`control.port`) | HTTP, IPv4 | les adresses de `control.allow` seulement |
| entrant | 9201 (`streaming.port`) | WebSocket (`ws`/`wss`), IPv4 et IPv6 | les navigateurs et le mediaserver |
| sortant | 443 | HTTPS et WSS | vers `api.mistral.ai` |

Le port de contrôle est en HTTP clair : il ne doit être joint que par des
serveurs, sur un réseau d'administration. S'il doit traverser un réseau non
sûr, placer un relais TLS (nginx, HAProxy) devant lui ; dans ce cas,
`control.allow` doit contenir l'adresse du relais.

Les deux ports sont au-dessus de 1024 : le service n'a pas besoin de root.

### Relier le mediaserver

Le mediaserver est un client comme les autres : il demande un jeton sur le
port de contrôle, puis ouvre ses flux sur le port de streaming. Trois
clés de la section `[speech]` de son fichier
`/etc/mediaserver/mediaserver.toml` :

```toml
[speech]
url = "http://speech.example.net:9200"
streaming_url = "wss://speech.example.net:9201"
account = "clinique-nord"
```

- son adresse doit figurer dans `control.allow` ;
- `streaming_url` en `wss://` vérifie le certificat contre le magasin du
  système, plus `[websocket.client] ca` si l'autorité est interne ;
- `account` est facultatif : il ventile les compteurs `usage` par compte.

Sans speech-server, le mediaserver sert les appels normalement : seule la
parole est refusée.

Après la modification, vérifier le fichier, puis redémarrer le mediaserver :

```sh
/opt/ives/bin/mediaserver --config /etc/mediaserver/mediaserver.toml --check
systemctl restart mediaserver
```

Le bloc `speech` de son `/status/general` dit si la parole est disponible
(`docs/reference/status-http.md` §3.9). Le mediaserver interroge le
`/status/general` de speech-server toutes les 5 s : son adresse doit donc
figurer dans `control.allow`.

## 7. API de contrôle (HTTP)

Toutes les routes sont sur le port de contrôle. Une adresse hors de
`control.allow` reçoit **403** sur toutes les routes, sans que le corps soit
lu.

### 7.1 `POST /control/token` — obtenir un jeton

Un jeton autorise **une** ouverture de flux, pour **une** fonction. Le
serveur de l'application demande un jeton par flux, puis le transmet au
navigateur (ou l'utilise lui-même). Il n'existe aucune ouverture de flux
sans jeton, même depuis une adresse autorisée.

Requête :

```sh
curl -s -X POST http://speech.example.net:9200/control/token \
     -H 'Content-Type: application/json' \
     -d '{"function": "tts", "ttl": 300, "account": "clinique-nord"}'
```

| Champ | Obligatoire | Règle |
|---|---|---|
| `function` | oui | `asr`, `tts`, `comp` ou `pred` |
| `ttl` | non | durée de validité en secondes, 1 à 3600 ; défaut 3600 |
| `account` | non | étiquette libre, 1 à 64 caractères `[A-Za-z0-9._-]` (un client, un service). Elle ventile la consommation dans `/status/general` et le journal. Absente : `"-"` |

Réponse **201** :

```json
{
  "token": "…43 caractères base64url…",
  "function": "tts",
  "account": "clinique-nord",
  "expiresAt": "2026-10-14T15:04:05Z"
}
```

| Code | Cause |
|---|---|
| 201 | jeton créé |
| 400 | corps vide ou invalide, JSON invalide, champ inconnu, `ttl` hors bornes, `account` mal formé, fonction inconnue |
| 403 | adresse non autorisée |
| 404 | route inconnue |
| 405 | méthode autre que `POST` |
| 413 | corps de plus de 4096 octets |
| 415 | `Content-Type` autre que `application/json` |

Une erreur a pour corps `{"error": "<raison>"}`.

Le jeton est consommé à l'ouverture du flux : une seconde ouverture avec le
même jeton reçoit 403. Les jetons vivent en mémoire : un redémarrage du
service les invalide tous.

### 7.2 `GET /control/voices` — lister les voix

```sh
curl -s http://speech.example.net:9200/control/voices
```

```json
{ "voices": [ { "alias": "fr-homme", "lang": "fr", "voiceId": "en_paul_neutral" } ] }
```

C'est la liste à proposer aux utilisateurs : l'application la demande au
serveur plutôt que d'en tenir une copie.

### 7.3 `GET /status/general` — l'état du serveur

Voir [§9](#9-surveiller).

## 8. API de streaming (WebSocket)

### 8.1 Ouvrir un flux

```
wss://speech.example.net:9201/streaming/<fonction>/<jeton>?<paramètres>
```

| Paramètre | Fonction | Défaut | Rôle |
|---|---|---|---|
| `lang` | toutes | `fr` | langue (code court). Pour `tts`, choisit la voix par défaut ; pour `comp`, la langue de correction ; pour `pred`, la langue des suggestions ; pour `asr`, la langue imposée à Mistral, en deux lettres seulement (`fr`, `en`) |
| `voice` | `tts` | première voix de `lang` | alias de voix (voir `GET /control/voices`) |
| `delay` | `asr` | `1000` | délai de transcription en ms, de 80 à 1200, ou 2400 exactement (seules valeurs que Mistral accepte) : plus court, le texte arrive plus vite ; plus long, il est plus juste |

Un paramètre d'une autre fonction, inconnu ou répété, est refusé (400).

Réponse HTTP avant l'ouverture :

| Code | Cause |
|---|---|
| 101 | flux ouvert |
| 400 | paramètre inconnu ou répété, langue ou voix non servie, langue de plus de deux lettres pour `asr`, `delay` hors bornes |
| 403 | jeton inconnu, expiré, déjà consommé, ou d'une autre fonction |
| 404 | chemin mal formé, ou fonction inconnue |
| 429 | `limits.max_sessions` atteint pour cette fonction. Toujours le cas pour `pred` tant que sa borne vaut `0` |
| 503 | fonction non servie, ou `tts` sans voix configurée |
| 500 | erreur interne |

La raison d'un 400 n'est pas envoyée au client : elle est dans le journal,
sur une ligne `-StreamingHandler: 400`.

Le serveur ne vérifie pas l'en-tête `Origin` : seul le jeton protège
l'ouverture.

Le jeton n'est consommé que si tout le reste est accepté : un client
refusé en 400, 429 ou 503 garde son jeton et peut réessayer.

Un Mistral injoignable ne donne pas d'erreur HTTP : le flux s'ouvre, puis
reçoit un message `error` fatal suivi de la fermeture 1013.

### 8.2 Règles communes

- **Trames texte** : un objet JSON par trame, avec un champ `type`.
- **Trames binaires** : audio PCM signé 16 bits petit-boutiste (S16LE),
  mono, 16 kHz, dans les deux sens.
- **Premier message** du serveur : `ready`. Le client attend `ready` avant
  d'envoyer de l'audio (`asr`).
- **Erreurs** : `{"type":"error","reason":"…","fatal":true|false}`.
  `fatal: true` : le serveur ferme juste après. `fatal: false` : le flux
  continue. Un message mal formé (« invalid JSON », « missing type »,
  « unexpected message », « unexpected binary frame ») donne une erreur non
  fatale.
- **Durées** : un flux sans message du client pendant `limits.idle_secs` est
  fermé ; un flux dure au plus `limits.max_session_secs`. Le client reçoit
  alors une erreur fatale `idle` ou `max duration`, puis la fermeture 1000.
- **Taille** : un message de plus de 64 Kio ferme le flux (erreur fatale
  `message too big`, puis 1009).
- **Codes de fermeture** :

| Code | Sens | Que faire |
|---|---|---|
| 1000 | fin normale (à l'initiative du client, après `done` en `asr`, ou borne de durée atteinte) | — |
| 1009 | message trop gros | découper les messages |
| 1001 | arrêt du serveur | rouvrir plus tard, avec un nouveau jeton |
| 1011 | erreur interne du serveur | consulter le journal |
| 1013 | Mistral indisponible ou fermé en cours de flux | rouvrir avec un **nouveau** jeton ; en `asr`, le texte de l'intervalle est perdu |

Le serveur ne reprend jamais seul une session Mistral tombée : il ferme,
et le client sait qu'il manque un morceau.

Le jeton passant dans l'URL, le journal n'écrit jamais le chemin en
entier : seulement la fonction et les six premiers caractères du jeton.

### 8.3 `tts` — du texte vers la voix

Message `ready` :

```json
{ "type": "ready", "function": "tts", "rate": 16000, "voice": "fr-homme", "lang": "fr" }
```

**Le client envoie** son texte au fil de la frappe :

| Message | Effet |
|---|---|
| `{"type":"text","text":"…"}` | ajoute du texte. `U+0008` efface le caractère précédent pas encore parti en synthèse ; `\n` ou `U+2028` termine la phrase |
| `{"type":"flush"}` | envoie tout de suite en synthèse le texte accumulé |
| `{"type":"stop"}` | vide la file et abandonne la phrase en cours |

Une phrase part en synthèse sur une ponctuation finale (`.`, `?`, `!`, `…`)
**suivie d'un blanc**, une fin de ligne, `flush`, ou après
`tts.phrase_silence_ms` sans frappe. « 3.5 » ou « ives.fr » ne coupent pas.
Une phrase sans fin de plus de 1 500 octets est coupée au dernier blanc.

Un effacement qui remonte dans du texte déjà parti en synthèse est ignoré :
le serveur ne revient jamais sur une phrase envoyée. Corriger du texte déjà
dit est l'affaire du client (par exemple : `stop`, puis « Correction : … »).

**Le serveur répond**, phrase par phrase, dans l'ordre :

```
{"type":"say","id":7,"text":"Bonjour, je suis en retard."}
… trames binaires : l'audio de la phrase 7 …
{"type":"done","id":7}
```

Les trames binaires entre `say` et `done` appartiennent à cette seule
phrase. L'audio arrive plus vite que le temps réel : le client le tamponne
et le joue à 16 kHz.

Après `stop`, le serveur répond `{"type":"stopped","ids":[…]}` (les
phrases abandonnées), et plus aucune trame audio n'arrive pour elles.

Erreurs propres :

| Message | Sens |
|---|---|
| `{"type":"error","id":7,"reason":"rejected","fatal":false}` | Mistral a refusé la phrase 7 (modération) ; la suivante part |
| `{"type":"error","reason":"backend unavailable","fatal":true}` + 1013 | Mistral ne répond pas |
| `{"type":"error","reason":"text must be a string","fatal":false}` | message `text` mal formé |

### 8.4 `asr` — de la voix vers le texte

Message `ready`, envoyé quand Mistral a accepté la session :

```json
{ "type": "ready", "function": "asr", "rate": 16000, "lang": "fr", "delay": 1000 }
```

**Le client envoie** des trames binaires de 20 à 500 ms d'audio, au rythme
réel, et ces messages :

| Message | Effet |
|---|---|
| `{"type":"pause"}` | le serveur cesse de transcrire et jette l'audio reçu ; le texte en attente arrive tout de suite. Au-delà de `asr.pause_close_secs`, la session Mistral est fermée, et rouverte à la reprise |
| `{"type":"resume"}` | reprend la transcription |
| `{"type":"done"}` | fin de parole : le serveur rend le texte restant, puis ferme avec 1000 (au plus tard 5 s après) |

L'audio envoyé avant `ready`, ou à la reprise après une pause longue, est
tamponné jusqu'à 5 s ; au-delà, il est jeté et le client reçoit
`{"type":"error","reason":"audio dropped while the backend opens","fatal":false}`.

**Le serveur rend** le texte par morceaux, ajoutés à la fin :

```json
{ "type": "text", "text": " en retard" }
```

Le texte n'est jamais corrigé après coup (pas de `U+0008`) : le paramètre
`delay` règle le compromis entre vitesse et justesse.

Erreurs fatales propres, suivies de 1013 :

| `reason` | Sens |
|---|---|
| `backend unavailable` | Mistral injoignable à l'ouverture |
| `backend timeout` | Mistral n'a pas confirmé la session en 10 s |
| `backend closed` | Mistral a fermé ou est tombé en cours de flux |

### 8.5 `comp` — corriger le texte avant qu'il soit dit

`comp` est sans état : chaque demande est indépendante.

Message `ready` :

```json
{ "type": "ready", "function": "comp", "rate": 16000, "lang": "fr" }
```

**Le client envoie** un morceau de texte (en général les derniers mots
terminés) et, en lecture seule, la fin du texte qui précède :

```json
{ "type": "check", "id": 7, "context": "Bonjour je voudrais", "text": " une piza svp" }
```

| Champ | Règle |
|---|---|
| `id` | obligatoire, nombre ou chaîne choisi par le client ; repris dans la réponse |
| `text` | obligatoire, au plus 500 caractères ; seul ce texte est corrigé |
| `context` | facultatif, au plus 500 caractères ; sert à la grammaire, jamais modifié |

**Le serveur répond** :

```json
{
  "type": "checked", "id": 7, "text": " une pizza svp",
  "changes": [ { "start": 5, "end": 9, "from": "piza", "to": "pizza" } ]
}
```

- `text` : le morceau corrigé ;
- `changes` : chaque correction, avec sa position `[start, end)` dans le
  morceau **envoyé**, en unités UTF-16 (celles des chaînes JavaScript).
  Sans correction, `changes` est vide et `text` identique à la demande.

Le serveur ne garde que des corrections de mots (orthographe, accord,
apostrophe) ; toute reformulation proposée par le modèle est écartée.
Exemple : « Jai » → « J'ai » est gardé, « Pouvez » → « Pouvez-vous » est
écarté.

Une demande est traitée à la fois ; une seconde attend ; une troisième
remplace celle qui attend, qui reçoit
`{"type":"error","id":…,"reason":"superseded","fatal":false}`.

Erreurs non fatales, avec l'`id` de la demande quand il est lisible :

| `reason` | Sens |
|---|---|
| `check needs an id, number or string` | `id` absent ou mal typé |
| `text and context must be strings` | `text` absent, ou un champ mal typé |
| `too long` | plus de 500 caractères |
| `superseded` | demande remplacée par une plus récente |
| `backend unavailable` | Mistral en échec |
| `unreadable answer` | réponse du modèle inexploitable |

Sur une erreur, le client peut utiliser son texte tel quel.

Usage recommandé côté client : envoyer `check` après 3 mots terminés, une
ponctuation ou 0,8 s sans frappe (jamais le mot en cours) ; sans
changement, envoyer le texte tout de suite ; avec des changements, les
proposer à l'utilisateur et n'envoyer qu'après sa validation.

### 8.6 `pred` — proposer la suite du texte

`pred` propose la suite de la phrase à une personne qui tape. Comme `comp`,
elle est sans état : chaque demande est indépendante.

**Avant de l'activer.** `pred` est coupée à l'installation
(`limits.max_sessions.pred` vaut `0`). Une fois activée, chaque demande
envoie chez Mistral AI le texte en cours de frappe et les dernières paroles
de l'interlocuteur. Elle coûte environ 600 tokens, et un message tapé
demande environ trois demandes. La réponse arrive en 0,8 s en médiane,
1,5 s au 95ᵉ centile. L'application doit en informer l'utilisateur.

Message `ready` :

```json
{ "type": "ready", "function": "pred", "rate": 16000, "lang": "fr" }
```

**Le client envoie** le texte en cours, jusqu'au curseur, et les derniers
tours du dialogue :

```json
{ "type": "predict", "id": 12,
  "dialog": [
    { "from": "me",    "text": "Bonjour, je voudrais un rendez-vous." },
    { "from": "other", "text": "Oui, pour quel jour ?" }
  ],
  "text": "Plutôt mar" }
```

| Champ | Règle |
|---|---|
| `id` | obligatoire, nombre ou chaîne choisi par le client ; repris dans la réponse |
| `text` | obligatoire, au plus 500 caractères ; peut être vide. Si le texte est plus long, envoyer sa fin |
| `dialog` | facultatif, 4 tours au plus, du plus ancien au plus récent. Deux tours suffisent |
| `dialog[].from` | `me` (la personne qui tape) ou `other` (son interlocuteur) |
| `dialog[].text` | au plus 500 caractères |

**Le serveur répond** :

```json
{ "type": "predicted", "id": 12, "replace": 3,
  "suggestions": ["mardi matin", "mardi après-midi", "mardi"] }
```

- `suggestions` : 0 à 4 suites, la plus probable d'abord, de 1 à 5 mots
  chacune. Une liste vide n'est pas une erreur ;
- `replace` : le nombre d'unités UTF-16 (celles des chaînes JavaScript) à
  retirer à la fin de `text` avant d'insérer la suggestion. C'est la
  longueur du mot en cours. Il vaut 0 quand `text` est vide ou finit par
  un blanc.

Dans l'exemple, le client retire « mar » et insère « mardi matin » : le
texte devient « Plutôt mardi matin ». Une suggestion reprend toujours les
caractères du mot en cours tels qu'ils sont tapés.

Un mot suivi d'une ponctuation sans blanc est traité de la même façon.
Après « Bonjour, », le serveur rend par exemple « Bonjour, je voudrais »
avec `replace` à 8. Ce premier mot s'ajoute aux 5 mots de la suite. Le
client peut masquer à l'affichage le début déjà tapé : `replace` donne sa
longueur.

Une demande est traitée à la fois ; une seconde attend ; une troisième
remplace celle qui attend, qui reçoit
`{"type":"error","id":…,"reason":"superseded","fatal":false}`.

Erreurs non fatales, avec l'`id` de la demande quand il est lisible :

| `reason` | Sens |
|---|---|
| `predict needs an id, number or string` | `id` absent ou mal typé |
| `text must be a string` | `text` absent ou mal typé |
| `invalid dialog` | `dialog` n'est pas une liste de tours valides |
| `too long` | plus de 500 caractères, ou plus de 4 tours |
| `superseded` | demande remplacée par une plus récente |
| `backend unavailable` | Mistral en échec |
| `unreadable answer` | réponse du modèle inexploitable |

Sur une erreur, le client n'affiche rien et la frappe continue.

Usage recommandé côté client :

- demander après 0,5 s sans frappe, juste après une suggestion acceptée,
  et quand l'interlocuteur finit de parler alors que le texte est vide ;
- laisser l'utilisateur accepter le début d'une suggestion, mot par mot :
  la suggestion entière est rarement juste ;
- ignorer une réponse dont l'`id` n'est pas celui de la dernière demande,
  ou qui arrive après une nouvelle frappe. Une demande remplacée n'est pas
  annulée chez Mistral : ses tokens sont facturés ;
- ne jamais valider une suggestion sans l'utilisateur : le modèle invente
  parfois un fait personnel (un numéro de dossier, une date) ;
- traiter un texte accepté comme un texte tapé : il passe par `comp` comme
  le reste.

### 8.7 Exemple de bout en bout

```sh
# 1. Le serveur d'application obtient un jeton
TOKEN=$(curl -s -X POST http://speech.example.net:9200/control/token \
        -H 'Content-Type: application/json' \
        -d '{"function":"comp","ttl":60}' | jq -r .token)

# 2. Le client ouvre le flux et envoie une demande (websocat)
echo '{"type":"check","id":1,"context":"","text":"je voudrait une piza"}' |
    websocat "wss://speech.example.net:9201/streaming/comp/$TOKEN?lang=fr"
```

## 9. Surveiller

### 9.1 Le journal

`/var/log/speech-server.log` (aussi `journalctl -u speech-server` pour les
démarrages et arrêts). Une ligne à l'ouverture et à la fermeture de chaque
flux (fonction, `account`, début du jeton, adresse du client, durée, unités
consommées) et une ligne par échec Mistral (code HTTP ou code de
fermeture). Le journal ne contient **jamais** le texte ni la voix des
utilisateurs, ni un jeton entier.

Le paquet livre sa rotation, `/etc/logrotate.d/speech-server` : chaque
semaine, huit semaines gardées, compressées. `copytruncate` parce que
systemd garde le fichier ouvert. Le fichier est conservé lors des mises à
jour : il peut être adapté.

### 9.2 `/status/general`

Sur le port de contrôle, depuis une adresse de `control.allow` :

```sh
curl -s http://127.0.0.1:9200/status/general              # JSON
curl -s 'http://127.0.0.1:9200/status/general?format=text'  # lecture humaine
```

| Bloc | Contenu |
|---|---|
| `server` | `product`, `version`, `pid`, `startedAt`, `uptimeSecs` |
| `backend` | `apiKey` (`present`/`absent`, jamais la clé) ; `mistral` : la dernière réponse de la sonde (`state` `up`, `down` ou `unknown`, `reason`, `checkedAt`) ; puis par service Mistral (`asr`, `tts`, `comp`, `pred`) : `lastSuccess`, `lastFailure`, `lastError`, `discarded` (réponses de correction ou de prédiction écartées car inexploitables) |
| `sessions` | par fonction : `open` (ouverts), `max` (borne configurée), `refused` (refus 429 cumulés) |
| `tokens` | `live` (valides, pas encore utilisés), `issued`, `consumed`, `expiredUnused` |
| `usage` | depuis le démarrage : `asrAudioSecs` (secondes d'audio transcrites), `ttsChars` (caractères synthétisés), `compTokens` (tokens de correction), `predTokens` (tokens de prédiction), puis le même détail par compte dans `usage.byAccount` |

Les unités de `usage` sont celles de la facturation Mistral. Deux écarts :
Mistral arrondit `asr` à la seconde entière par session, et `ttsChars`
compte aussi les phrases arrêtées par `stop` ou refusées. Les compteurs repartent de zéro à chaque
redémarrage ; pour un suivi dans la durée, relever `/status/general`
périodiquement.

À surveiller en priorité :

- `backend.mistral.state` à `down` : Mistral ne répond pas, ou refuse la
  clé. `reason` dit lequel, par exemple `Mistral refuses the API key (HTTP 401)`
  ou `Mistral unreachable: Couldn't connect to server`. La sonde tourne même
  sans aucun appel : elle voit la panne commencer et finir. Le journal écrit
  une ligne `-BackendProbe:` à chaque changement d'état ;
- `backend.<service>.lastFailure` plus récent que `lastSuccess` : Mistral
  est en échec pour ce service ;
- `sessions.<fonction>.refused` qui augmente : `limits.max_sessions` est
  trop bas ;
- `tokens.expiredUnused` qui augmente vite : l'application demande des
  jetons qu'elle n'utilise pas, ou avec un `ttl` trop court.

## 10. Dépannage

| Symptôme | Cause probable | Action |
|---|---|---|
| Le service ne démarre pas, « cannot find the Mistral key » | `/etc/mediaserver/speech-api.key` absente | §3.1, puis `systemctl start` |
| Le service ne démarre pas, `status=78`, pas de relance | erreur de configuration ou de clé : systemd ne relance pas | lire le journal, corriger, `systemctl start` |
| `systemctl reload` échoue | fichier invalide : rien n'a été rechargé | lire la cause affichée, corriger, recommencer |
| Le service ne démarre pas, « unknown key '…' » | faute de frappe dans le fichier | corriger ; `--check` (§4.3) |
| Le service ne démarre pas, « 'control.allow' must be a non-empty list » | liste vide ou absente | y mettre au moins une adresse |
| Le service ne démarre pas, « holds an IPv6 entry » | entrée IPv6 dans `control.allow` | le port de contrôle est IPv4 seulement : retirer l'entrée |
| `reload` sans effet | clé à redémarrage (ports, TLS, `mistral.*`) | lire le journal ; `restart` |
| 403 sur le port de contrôle | adresse hors `control.allow` (derrière un relais : l'adresse du relais) | ajouter l'adresse, puis `reload` |
| 400 à l'ouverture d'un flux | paramètre refusé | la raison est dans le journal, ligne `-StreamingHandler: 400` |
| 403 à l'ouverture d'un flux | jeton expiré, déjà utilisé, ou d'une autre fonction | un jeton par flux, de la bonne fonction |
| 429 à l'ouverture d'un flux | `limits.max_sessions` atteint | augmenter la borne, puis `reload` |
| 503 sur `tts` | aucun bloc `[[voices]]` | déclarer une voix, puis `reload` |
| Le navigateur n'ouvre pas le WebSocket | page `https://` et `streaming.secure` à `false`, ou certificat non reconnu | `wss://` avec un certificat d'une autorité connue (§4.2) |
| Flux fermés en 1013 | Mistral indisponible | `backend` dans `/status/general` ; état du service sur le site de Mistral |
| La synthèse traîne quand beaucoup parlent | `mistral.workers` saturé | augmenter `mistral.workers`, puis `restart` |
| Fermeture au bout d'une minute sans parler | `limits.idle_secs` | le client envoie de l'audio (même du silence) ou un message ; ou augmenter la borne |

## 11. Désinstaller

```sh
systemctl disable --now speech-server
dnf remove mediaserver-speech        # ou : apt remove mediaserver-speech
```

La clé (`/etc/mediaserver/speech-api.key` ou `.cred`), les drop-ins de
`/etc/systemd/system/speech-server.service.d/` et le journal restent :
les supprimer à la main, et révoquer la clé dans la console Mistral si le
serveur n'est pas réinstallé.
