# Serveur Redis-like — Benchmarks epoll vs io_uring

Serveur clé-valeur minimal parlant le protocole RESP, comparé selon deux
modèles d'I/O : **epoll** et **io_uring**.

---

## 1. Machine de test

| Élément            | Valeur |
|--------------------|--------|
| CPU                | AMD Ryzen 5 7600 6-Core (12 threads vus) |
| Noyau              | 6.18.58.1-microsoft-standard-WSL2 |
| Environnement      | WSL2 (Windows) |
| OS                 | Debian GNU/Linux 12 (bookworm) |
| Compilateur        | g++ `g++ 12.2.0 (Debian 12.2.0-14+deb12u1)`, `-O3` |
| liburing           | `...` |

> Serveur mono-thread, épinglé sur le CPU 0 (`taskset -c 0`).
> Le client tourne sur les CPU 1 à 3 : il ne partage pas le cœur du serveur.

---

## 2. Implémentation

### Serveur
- Stockage clé-valeur en mémoire, commandes `PING`, `SET`, `GET`, `DEL`.
- Protocole **RESP**.
- **Aucun contrôle avancé** : pas de types, pas d'expiration (TTL), pas de
  persistance, pas d'authentification, pas de vérification d'erreurs métier.
- Stockage : `std::map` (identique pour les deux modèles).

### Modèle epoll
- **Edge-triggered** (`EPOLLET`).
- Sockets **non-bloquants**, lecture en boucle jusqu'à **`EAGAIN`**.
- Réponse envoyée en activant `EPOLLOUT`, puis en le désactivant une fois tout envoyé.

### Modèle io_uring
- Deux rings : **SQ** (Submission Queue) et **CQ** (Completion Queue) ; on y
  dépose des SQE (entrées de soumission) et on y lit des CQE (entrées de
  complétion).
- `accept` / `recv` / `send` soumis au ring, **une opération à la fois par connexion**.
- Une soumission par tour de boucle (`io_uring_submit_and_wait`).

---

## 3. Protocole de benchmark

Script : `bench_all.sh` (voir annexe). Chaque test est lancé **3 fois** ; les
tableaux donnent la **médiane**. Le serveur est redémarré à chaque passe, et
`perf stat` est attaché au serveur uniquement pendant la charge.

| Test | Outil | Paramètres |
|------|-------|------------|
| `rb pipeline` | redis-benchmark | `-t set,get -n 1M -P 16 -c 50` |
| `rb c2000` | redis-benchmark | `-t set,get -n 1M -c 2000` (sans pipeline) |
| `rb r100k` | redis-benchmark | `-t set,get -n 1M -P 16 -c 50 -r 100000` |
| `mt c51` | memtier_benchmark | 3 threads × 17 connexions, 30 s, ratio SET:GET 1:10, 100 000 clés pré-remplies, valeurs de 32 octets |
| `mt c51 P16` | memtier_benchmark | idem, `--pipeline=16` |

> memtier : clés **pré-remplies** avant chaque test (100 % de hits GET) et
> `--distinct-client-seed --randomize` (chaque connexion tire ses propres clés).

### Indicateurs
- **ops/s** : débit.
- **p99** : latence sous laquelle tombent 99 % des requêtes.
- **µs/req** : temps CPU du serveur par requête (`task-clock` / nombre de requêtes).
- **instr/req** et **IPC** (instructions par cycle).
- **Charge du serveur** = ops/s × µs/req : proche de **1,0**, le serveur est
  saturé ; nettement en dessous, c'est le **client** qui limite le débit.

---

## 4. Résultats (médianes de 3 passes)

### Débit et latence

| Test | epoll (ops/s) | io_uring (ops/s) | Écart | p99 epoll | p99 io_uring |
|------|---------------|------------------|-------|-----------|--------------|
| rb pipeline | 1 897 373 | 1 731 975 | epoll +10 % | 0,49 ms | 0,34 ms |
| rb c2000 | 119 105 | 109 650 | epoll +9 % | 10,5 ms | 13,7 ms |
| rb r100k | 1 135 912 | 1 642 196 | io_uring +45 % | 1,02 ms | 0,60 ms |
| mt c51 | 118 785 | 196 641 | io_uring +66 % | 0,58 ms | 0,36 ms |
| mt c51 P16 | 1 001 904 | 1 491 480 | io_uring +49 % | 1,12 ms | 0,73 ms |

### Coût CPU (serveur)

| Test | µs/req epoll | µs/req io_uring | instr/req epoll | instr/req io_uring | IPC epoll | IPC io_uring |
|------|--------------|-----------------|-----------------|--------------------|-----------|--------------|
| rb pipeline | 0,51 | 0,53 | 2 797 | 2 705 | 1,20 | 1,28 |
| rb c2000 | 7,68 | 6,51 | 22 058 | 19 641 | 0,66 | 0,71 |
| rb r100k | 0,88 | 0,61 | 3 333 | 3 088 | 0,84 | 1,05 |
| mt c51 | 8,42 | 5,08 | 21 610 | 17 677 | 0,63 | 0,84 |
| mt c51 P16 | 1,00 | 0,67 | 3 652 | 3 394 | 0,86 | 1,09 |

### Charge du serveur (ops/s × µs/req)

| Test | epoll | io_uring | Facteur limitant |
|------|-------|----------|------------------|
| rb pipeline | 0,97 | 0,92 | proche de la saturation des deux côtés |
| rb c2000 | 0,91 | **0,71** | **client** (redis-benchmark, mono-thread) |
| rb r100k | 1,0 | 1,0 | serveur |
| mt c51 | 1,0 | 1,0 | serveur |
| mt c51 P16 | 1,0 | 1,0 | serveur |

### Autres compteurs (médianes)

| Test | context-switches epoll | context-switches io_uring |
|------|------------------------|---------------------------|
| rb pipeline | 4 928 | 13 811 |
| rb c2000 | 180 861 | 43 037 |
| rb r100k | 169 | 236 |
| mt c51 | 1 086 | 1 214 |
| mt c51 P16 | 839 | 717 |

`cpu-migrations` = 0 partout (serveur épinglé).

---

## 5. Analyse

Faits :
- **Quand le serveur est saturé** (`rb r100k`, `mt c51`, `mt c51 P16`),
  **io_uring est plus rapide de 45 à 66 %**, avec une latence p99 plus basse de 35 à 41 %.
  Il coûte **31 à 40 % de CPU en moins par requête** : il exécute moins
  d'instructions par requête, et avec un meilleur IPC.
- **Quand le client limite** (`rb c2000`, et en partie `rb pipeline`), **epoll
  est devant d'environ 10 %**. Dans ces tests, le débit dépend surtout de la
  vitesse d'un aller-retour, et epoll répond un peu plus vite à une requête isolée.
- Même en `rb c2000`, io_uring coûte **15 % de CPU en moins par requête**
  (6,51 µs contre 7,68 µs) : il n'utilise que 0,71 cœur, le reste du temps il
  attend le client.
- **Latence p99 à 2000 connexions** : io_uring est moins bon (13,7 ms contre 10,5 ms).
- **Context-switches à 2000 connexions** : io_uring en fait 4× moins (43 037 contre 180 861).

Interprétation :
- redis-benchmark n'utilise qu'un seul thread : il ne sature pas toujours le
  serveur. memtier, multi-thread, le sature ; il mesure donc mieux la
  **capacité** du serveur.
- Côté epoll, chaque requête sans pipeline coûte environ 6 appels système
  (`epoll_wait`, `read`, `read` → EAGAIN, `epoll_ctl` pour activer EPOLLOUT,
  `write`, `epoll_ctl` pour le désactiver).

### Comparaison avec la version précédente de ce README

Les mesures précédentes (VirtualBox, noyau 6.12, client non épinglé,
redis-benchmark uniquement) donnaient epoll gagnant sur tous les tests. Avec
client et serveur sur des cœurs séparés, un noyau 6.18 sous WSL2, et un client
capable de saturer le serveur (memtier), le résultat s'inverse dès que le
serveur est le facteur limitant.

---

## 6. Pistes d'optimisation (non incluses dans ces mesures)

- **io_uring** : attente groupée (`min_wait`, Linux ≥ 6.12), `accept` et `recv`
  multishot avec buffer ring, plus d'allocation par opération, envois groupés.
- **epoll** : écrire immédiatement, et n'activer EPOLLOUT qu'en cas d'EAGAIN.
- **Stockage** : table de hachage sans allocation par entrée.

---

## Annexe — script de benchmark

`bench_all.sh` : lance le serveur épinglé sur le CPU 0, exécute les 5 tests
(redis-benchmark et memtier_benchmark) sur les CPU 1 à 3, attache `perf stat`
au serveur pendant chaque test, et écrit un fichier `bench_<label>_<date>.txt`.

```bash
sudo RUNS=3 ./bench_all.sh epoll ./server      # sur la branche main
sudo RUNS=3 ./bench_all.sh io_uring ./server   # sur la branche io_uring
```

Variables : `RUNS` (passes), `N` (requêtes redis-benchmark), `TIME` (durée
memtier en s), `KEYS` (nombre de clés), `SERVER_CPU`, `CLIENT_CPU`, `PORT`.

Prérequis : `perf`, `redis-benchmark`, `memtier_benchmark`, `taskset`, lancement en root
(perf et `ulimit -n`).