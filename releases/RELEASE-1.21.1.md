# Medooze mediaserver 1.21.1

Le nombre de connexions simultanées de l'API de contrôle se règle.

## Connexions de contrôle : la limite se règle

Le port de contrôle sert 15 connexions à la fois, et chaque file d'événements lue en occupe une. La nouvelle clé `[control] max_connections` de `mediaserver.toml` change cette limite (2 à 4096, 15 par défaut).

Une connexion prend 3 descripteurs de fichiers. Le serveur lit la limite système au démarrage et réserve à l'API la moitié au plus : 170 connexions pour 1024 descripteurs. Une valeur plus haute est ramenée à ce maximum, avec une erreur dans le journal.

## Mise à jour

Aucun réglage n'est à changer. Installer les paquets, puis `systemctl restart mediaserver`.

N'ajouter `max_connections` à `mediaserver.toml` qu'après la mise à jour : la version 1.21.0 ne connaît pas cette clé et refuse de démarrer.
