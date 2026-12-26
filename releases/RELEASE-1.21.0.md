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

## Mise à jour

Aucun réglage ne change. Installer les paquets, puis `systemctl restart mediaserver`.

## Autres changements

- La suite de tests compile avec GCC 15 : un `#include <algorithm>` manquait.
