# Medooze mediaserver 1.21.1

Le serveur tient dans la durée sous forte charge, et le nombre de connexions simultanées de l'API de contrôle se règle.

## Tenue en charge (release 2)

Ces corrections sont dans les paquets `1.21.1-2`.

- **Le serveur ne s'arrête plus quand les fichiers ouverts viennent à manquer.** Il s'éteignait au-delà d'environ 1024 descripteurs. Il prend désormais au démarrage tout ce que le système autorise (`-Open files: N at most` dans le journal), et s'il en manque quand même, il refuse le nouvel appel et garde ceux en cours.
- **Le texte sur data channel ne perd plus de mémoire.** Chaque jambe WebRTC avec texte laissait environ 100 Ko derrière elle.
- **Deux media servers reliés en ICE ne saturent plus les processeurs.** Chacun répondait à chaque vérification de l'autre par une nouvelle, sans fin. Une vérification part au plus chaque seconde vers une même adresse.
- **L'arrêt aboutit même avec des contrôleurs connectés.** Il pouvait rester bloqué tant qu'une file d'événements était lue.

## Connexions de contrôle : la limite se règle

Le port de contrôle sert 15 connexions à la fois, et chaque file d'événements lue en occupe une. La nouvelle clé `[control] max_connections` de `mediaserver.toml` change cette limite (2 à 4096, 15 par défaut).

Une connexion prend 3 descripteurs de fichiers. Le serveur lit la limite système au démarrage et réserve à l'API la moitié au plus : 170 connexions si le système n'en autorise que 1024. Une valeur plus haute est ramenée à ce maximum, avec une erreur dans le journal.

## Mise à jour

Aucun réglage n'est à changer. Installer les paquets, puis `systemctl restart mediaserver`.

N'ajouter `max_connections` à `mediaserver.toml` qu'après la mise à jour : la version 1.21.0 ne connaît pas cette clé et refuse de démarrer.
