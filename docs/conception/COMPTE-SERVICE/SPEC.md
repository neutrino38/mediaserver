# Les deux serveurs sous des comptes non privilégiés

> Statut : **conception validée**. Rien n'est codé.
>
> Périmètre : `mediaserver` et `speech-server`, leurs unités systemd et leurs
> paquets (RPM et `.deb`).

## 1. Objectif

Le mediaserver tourne en root. Rien dans son code ne l'exige : ses ports par
défaut sont tous au-dessus de 1024, et il n'appelle aucune fonction réservée
à root. Mais root lui donne des droits qu'il ne doit pas avoir.
L'exemple le plus grave : `RecorderRecord` écrit le fichier au chemin que donne
le contrôleur. Un accès au port XML-RPC suffit donc, aujourd'hui, à écraser
n'importe quel fichier du système, `/etc/passwd` compris.

`speech-server` tourne déjà sous son compte, `speech`. Les deux serveurs
partagent pourtant des fichiers : le certificat `/etc/mediaserver/mcu.crt`
et sa clé.

Cette SPEC donne au mediaserver son propre compte, et aux deux comptes un
**groupe commun** pour les fichiers partagés. Elle range aussi les journaux
des deux serveurs dans **un répertoire commun**, `/var/log/mediaserver/`.

## 2. Comptes et groupes

| | `mediaserver` | `speech` |
|---|---|---|
| Compte | `mediaserver` (système, `nologin`) | `speech` (existe déjà) |
| Groupe principal | `mediaserver` | `speech` |
| Groupes en plus | `render` (le GPU) | `mediaserver` |

- **Le groupe `mediaserver` est le groupe commun.** Il donne accès aux
  fichiers partagés (§3). `speech` y entre ; `mediaserver` l'a comme groupe
  principal.
- **Deux comptes, pas un seul** : la clé Mistral reste lisible par `speech`
  seul. Le mediaserver est le processus le plus exposé (parseurs RTP, RTMP,
  BFCP, API XML-RPC qui écrit des fichiers) : une faille chez lui ne doit pas
  donner accès à la facturation Mistral.
- **Chaque paquet crée ce dont il a besoin, si c'est absent**, dans son
  script d'avant installation (`%pre`, `preinst`). `mediaserver-speech`
  s'installe aussi seul, sur une machine dédiée : il crée donc lui aussi le
  groupe `mediaserver` s'il manque.

  ```sh
  # paquet mediaserver
  getent group mediaserver >/dev/null || groupadd -r mediaserver
  getent passwd mediaserver >/dev/null || useradd -r -g mediaserver -d /var/lib/mediaserver -s /sbin/nologin -c "IVeS mediaserver" mediaserver
  getent group render >/dev/null && usermod -a -G render mediaserver

  # paquet mediaserver-speech
  getent group mediaserver >/dev/null || groupadd -r mediaserver
  getent group speech >/dev/null || groupadd -r speech
  getent passwd speech >/dev/null || useradd -r -g speech -d / -s /sbin/nologin -c "IVeS speech-server" speech
  usermod -a -G mediaserver speech
  ```

- **Le groupe `render` est donné au compte, pas à l'unité.** Écrire
  `SupplementaryGroups=render` dans l'unité empêcherait le service de démarrer
  sur une machine sans ce groupe (pas de pilote GPU installé). `usermod` ne
  l'ajoute que s'il existe.

## 3. Fichiers et droits

| Chemin | Propriétaire | Mode | Lu ou écrit par |
|---|---|---|---|
| `/etc/mediaserver/` | `root:mediaserver` | `0750` | les deux serveurs |
| `mcu.crt` | `root:mediaserver` | `0644` | les deux (DTLS, `wss://`) |
| `mcu.key` | `root:mediaserver` | `0640` | les deux |
| configuration du mediaserver | `root:mediaserver` | `0640` | `mediaserver` |
| configuration de speech-server | `root:speech` | `0640` | `speech` |
| `speech-api.key` | `root:root` | `0600` | l'unité, qui la copie pour `speech` (inchangé) |
| `/var/log/mediaserver/` | `root:mediaserver` | `0770` | systemd, `mediaserver` (§4) |
| `/var/lib/mediaserver/` | `mediaserver:mediaserver` | `0750` | `mediaserver` (logo par défaut) |

**`mcu.key` aujourd'hui.** `certcommunication.sh` la crée dans le `%post`,
avec l'umask de root. Elle est donc probablement en `0644`, lisible par tous
les comptes de la machine. C'est **à vérifier** sur un serveur installé. Le
script pose désormais `umask 027` et les droits du tableau, et le `%post`
corrige une clé existante (`chgrp mediaserver`, `chmod 0640`).

La configuration est aujourd'hui `/etc/sysconfig/mediaserver` et
`speech-config.json` ; elle deviendra les deux fichiers TOML de la SPEC
CONFIG-TOML. Les droits du tableau valent pour l'un comme pour l'autre.

## 4. Les journaux dans `/var/log/mediaserver/`

| Fichier | Écrit par | Avant |
|---|---|---|
| `mediaserver.log` | systemd (`StandardOutput=append:`) pour le mediaserver | `/var/log/mcu.log` |
| `http.log` | le mediaserver lui-même (Abyss) | `/var/log/http.log`, le répertoire courant |
| `speech-server.log` | systemd pour speech-server | `/var/log/speech-server.log` |

- **systemd ouvre les deux journaux principaux en root**, avant de passer au
  compte du service. Le compte n'a donc pas besoin d'écrire dans le
  répertoire pour eux. C'est déjà le cas de speech-server sur dev71.
- **`http.log` est écrit par le mediaserver**, dans son répertoire courant.
  `WorkingDirectory=/var/log/mediaserver` le range là, et c'est pour lui que
  le répertoire est inscriptible par le groupe (`0770`). Les core dumps du
  mediaserver y atterrissent aussi, quand `kernel.core_pattern` est un chemin
  relatif.
- **Le répertoire appartient au paquet, pas à une unité.** Ce n'est donc pas
  un `LogsDirectory=` : systemd en change le propriétaire au compte de l'unité
  qui démarre. Deux unités de comptes différents se le reprendraient à chaque
  démarrage. Le paquet le crée (`%dir %attr(0770,root,mediaserver)`, et
  `install -d` dans le `.deb`), et le paquet speech le crée aussi s'il manque.
- **logrotate refuse un répertoire inscriptible par un autre groupe que
  root.** Il s'arrête sur « insecure permissions » et ne tourne plus rien.
  Chaque fichier de `/etc/logrotate.d/` déclare donc `su root mediaserver`.
  Le reste ne change pas : `copytruncate`, parce que systemd garde le fichier
  ouvert.

  ```
  /var/log/mediaserver/mediaserver.log /var/log/mediaserver/http.log {
      su root mediaserver
      daily
      rotate 14
      maxsize 500M
      compress
      missingok
      notifempty
      copytruncate
  }
  ```

- Les anciens fichiers (`/var/log/mcu.log`, `/var/log/speech-server.log`,
  `/var/log/http.log`) ne sont ni déplacés ni supprimés par la mise à jour :
  ils restent pour la consultation, et la rotation ne les touche plus.

## 5. Les unités systemd

**`mediaserver.service`** :

```ini
[Service]
User=mediaserver
Group=mediaserver
WorkingDirectory=/var/log/mediaserver
StandardOutput=append:/var/log/mediaserver/mediaserver.log
StandardError=append:/var/log/mediaserver/mediaserver.log
LimitCORE=infinity

NoNewPrivileges=yes
ProtectSystem=full
ProtectHome=yes
PrivateTmp=yes
ProtectKernelTunables=yes
ProtectControlGroups=yes
RestrictAddressFamilies=AF_INET AF_INET6 AF_UNIX AF_NETLINK
```

**`speech-server.service`** : `User=speech` et son durcissement ne changent
pas. Seuls `StandardOutput=` et `StandardError=` passent à
`/var/log/mediaserver/speech-server.log`. `ProtectSystem=strict` ne gêne pas :
systemd ouvre le fichier avant le cloisonnement.

**Ce qu'il ne faut pas écrire dans l'unité du mediaserver**, parce que ça
casse sans erreur visible :

| Directive | Effet |
|---|---|
| `PrivateDevices=yes` | cache `/dev/dri` : la VAAPI se replie sur le CPU en silence |
| `RestrictAddressFamilies=` sans `AF_NETLINK` | `getifaddrs` passe par netlink : `AddressProfiles` ne voit plus les adresses de la machine, et le serveur refuse de démarrer |
| `ProtectSystem=strict` | rend tout le disque en lecture seule, sauf les chemins déclarés : les enregistrements échouent tant que leurs répertoires ne sont pas déclarés (§7) |
| `SupplementaryGroups=render` | empêche le démarrage là où le groupe n'existe pas (§2) |

`LimitCORE=infinity` reste : un compte non privilégié ne peut pas relever sa
limite dure lui-même, et le `setrlimit` de `main()` ne fait que reprendre ce
que l'unité donne.

Les ports sous 1024 ne sont pas prévus. Un déploiement qui en a besoin (par
exemple `wss://` sur 443) ajoute un drop-in avec
`AmbientCapabilities=CAP_NET_BIND_SERVICE`. La doc exploitant le décrit.

## 6. La VAAPI sous le compte

Le serveur emploie le *render node* `/dev/dri/renderD128`. Ce fichier est fait
pour qu'un programme non privilégié se serve du GPU : il suffit d'être dans
son groupe, `render` en général, `video` sur certaines distributions.

**Le piège** : sans ce groupe, rien n'échoue. Le serveur se replie sur le
CPU, et seul `hardware.vaapi = false` dans `/status/general` le montre. La
recette et la doc exploitant vérifient donc, après chaque installation :

```sh
ls -l /dev/dri/renderD128              # le groupe propriétaire : render ou video
sudo -u mediaserver vainfo             # la VAAPI vue par le compte
curl -s localhost:8080/status/general | jq .capabilities.hardware.vaapi   # true
```

La sonde de démarrage (`--hwprobe`) tourne sous le même compte : son verdict,
dans le journal, le confirme aussi.

Si le device appartient à `video` et pas à `render`, le `%pre` ajoute le
compte au groupe propriétaire du device, quel que soit son nom
(`stat -c %G /dev/dri/renderD128`), en plus de `render`.

**Dans un conteneur LXC** (dev71), le device vient de l'hôte. Dans le
conteneur, son groupe peut apparaître comme `nobody` si le GID n'est pas
reporté. root du conteneur y accède peut-être par les droits « autres », un
compte ordinaire non. C'est la configuration du passage de device dans LXC
qui le règle (le GID du groupe, ou le mode du device côté hôte), pas le
mediaserver. La doc exploitant le dit, avec la commande `ls -l` ci-dessus
lancée dans le conteneur.

## 7. Les fichiers que l'API fait écrire

Les méthodes qui écrivent un fichier à un chemin donné par le contrôleur
sont, à ce jour, `RecorderCreate`/`RecorderRecord` (JSR-309),
`StartRecordingParticipant` et `StartRecordingBroadcaster` (MCU). Les
Players lisent aussi un chemin donné.

**Avec le compte seul** (lots 1 et 2), le serveur écrit là où le compte
`mediaserver` peut écrire. Les répertoires d'enregistrement doivent donc
appartenir au groupe `mediaserver` et lui être inscriptibles. Un fichier créé
garde l'umask par défaut (`0022`) : il reste lisible par les autres
applications, comme aujourd'hui. Le pire qu'une requête XML-RPC hostile
puisse faire devient « écraser un enregistrement ».

**Avec des répertoires déclarés** (lot 4, après CONFIG-TOML) :

- une clé `[recorder].directories` liste les répertoires autorisés ;
- toute méthode qui écrit un fichier refuse un chemin hors de ces
  répertoires, avec un message qui nomme le chemin et la clé ;
- le contrôle porte sur le chemin **résolu** du répertoire parent
  (`realpath`) : sans cela, un lien symbolique ou un `..` sortirait de la
  liste ;
- l'unité peut alors passer à `ProtectSystem=strict`, avec un drop-in
  `ReadWritePaths=` qui reprend les mêmes répertoires. L'unité ne lit pas le
  fichier TOML : les deux listes sont à tenir ensemble, et la doc exploitant
  le dit.

Le contrôle des chemins est une fonction pure, testée seule : chemin
autorisé, `..`, lien symbolique vers l'extérieur, répertoire absent, liste
vide.

## 8. La mise à jour d'un serveur installé

- Le paquet crée les comptes et les groupes (§2), les répertoires (§3, §4),
  et corrige les droits de `/etc/mediaserver` et de `mcu.key`.
- **Les répertoires d'enregistrement existants appartiennent à root.** Le
  paquet ne peut pas les deviner : c'est le contrôleur qui choisit les
  chemins. Après la mise à jour, un enregistrement y échoue. Les notes de
  version le disent en tête, avec la commande à lancer :

  ```sh
  chgrp -R mediaserver /var/spool/recordings
  chmod -R g+w /var/spool/recordings
  ```

  Le mediaserver dit pourquoi un enregistrement échoue (`Permission denied`
  et le chemin), dans son journal et dans l'erreur rendue au contrôleur.
- Le compte change le propriétaire des fichiers que le serveur crée : les
  enregistrements nouveaux appartiennent à `mediaserver:mediaserver`. Une
  application qui les supprime doit être dans le groupe `mediaserver`, ou les
  répertoires doivent porter le bit setgid et des droits de groupe adaptés.

## 9. Plan

| Lot | Contenu | Condition de fin |
|---|---|---|
| 1 | Comptes, groupes, répertoires, droits (`%pre`, `%post`, `preinst`, `postinst`) ; `certcommunication.sh` | RPM installé sur AlmaLinux 9 : comptes, groupes et droits du §3 vérifiés |
| 2 | Les deux unités (§5), les journaux dans `/var/log/mediaserver/`, logrotate | sur une VM avec GPU **et** sur dev71 (LXC) : les deux services démarrent, `vaapi = true`, rotation forcée (`logrotate -f`) sans erreur, un enregistrement JSR-309 et un MCU réussis |
| 3 | Docs : `README.md`, `CLAUDE.md` (lancement, `/var/log/mcu.log`), `NETWORK-CONFIGURATION.md`, `SPEECH-SERVER.md`, recettes de `docs/maintenance/` ; notes de version (§8) | relu par un exploitant |
| 4 | Répertoires d'enregistrement déclarés (§7), après le lot 2 de CONFIG-TOML | tests de la fonction pure verts ; `ProtectSystem=strict` en recette |
