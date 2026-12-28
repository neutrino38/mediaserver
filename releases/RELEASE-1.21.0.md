# Medooze mediaserver 1.21.0

Le texte en temps réel passe maintenant vers un client WebRTC que le serveur appelle. Jusqu'ici, il ne passait dans aucun sens sur cette jambe.

## Texte sur data channel : l'offrant ouvre le canal

RFC 8865 demande à celui qui **offre** le data channel de créer le canal `t140`. Le serveur attendait toujours que le client le fasse. Quand le contrôleur offrait la section, par exemple vers l'agent d'une file d'attente, chaque côté attendait donc l'autre.

| Qui offre | Qui crée le canal en 1.20.0 | Qui crée le canal en 1.21.0 |
|---|---|---|
| le client | le client | le client (inchangé) |
| le serveur | personne | **le serveur** |

- Le contrôleur signale une offre en passant `remoteSctpPort = 0` à `SetupDataChannel` ou à `SetupParticipantDataChannel`. elixip le fait déjà : il n'y a rien à changer de son côté ;
- le texte reçu avant l'ouverture du canal attend, comme avant : 32 trames et 5 secondes au plus ;
- si les deux côtés créent un canal en même temps, celui dont le numéro de flux est le plus bas est retenu. Le texte arrivé sur l'autre n'est pas perdu.

Un contrôleur qui passait `0` en **réponse** à une offre doit maintenant passer le `a=sctp-port` du client, ou 5000 si le client n'en donne pas.

Contrat : `docs/JSR-309-API.md`, `SetupDataChannel`. Conception : `docs/conception/T140-DC/SPEC.md` §13.4.

## Logs de debug : activation à chaud

Le nouveau point HTTP `/status/loglevel` active et désactive les logs de debug sans redémarrer le mediaserver, donc sans couper les appels.

```sh
curl http://mediaserver:8080/status/loglevel                           # lire
curl --json '{"debug":true}'  http://mediaserver:8080/status/loglevel  # activer
curl --json '{"debug":false}' http://mediaserver:8080/status/loglevel  # désactiver
```

- Le changement n'est pas enregistré : au redémarrage, `[log] debug` de `mediaserver.toml` reprend la main ;
- comme les autres `/status/*`, ce point n'a pas d'authentification. Le réserver au réseau d'administration.

Contrat : `docs/reference/loglevel-http.md`.

## Connexions de contrôle : la limite se règle

Le port de contrôle sert 15 connexions à la fois, et chaque file d'événements lue en occupe une. La nouvelle clé `[control] max_connections` de `mediaserver.toml` change cette limite (2 à 4096, 15 par défaut).

Une connexion prend 3 descripteurs de fichiers. Le serveur lit la limite système au démarrage et réserve à l'API la moitié au plus : 170 connexions pour 1024 descripteurs. Une valeur plus haute est ramenée à ce maximum, avec une erreur dans le journal.

## Mise à jour

Aucun réglage n'est à changer. Installer les paquets, puis `systemctl restart mediaserver`.

## Autres changements

- La suite de tests compile avec GCC 15 : un `#include <algorithm>` manquait.
