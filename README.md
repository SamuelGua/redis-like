# Serveur Redis-like — Benchmarks epoll vs io_uring

Serveur clé-valeur minimal parlant le protocole RESP, comparé selon deux
modèles d'I/O : **epoll** et **io_uring** (version non optimisée).

---

## 1. Machine de test

| Élément            | Valeur |
|--------------------|--------|
| CPU                | AMD Ryzen 5 7600 6-Core |
| RAM                | 3.8 GiB |
| Noyau              | 6.12.116+deb13-amd64 |
| OS                 | Debian GNU/Linux 13 (trixie) |
| Compilateur        | g++ (Debian 14.2.0-19) 14.2.0, `-O3` |
| liburing           | 2.9 |
| Virtualisation     | Oracle VirtualBox |

> Serveur mono-thread : seule la performance d'un cœur est sollicitée.


---

## 2. Implémentation

### Serveur
- Stockage clé-valeur en mémoire, commandes `PING`, `SET`, `GET`, `DEL`.
- Protocole **RESP**.
- **Aucun contrôle avancé** : pas de types, pas d'expiration (TTL), pas de
  persistance, pas d'authentification, pas de vérification d'erreurs métier.
- Stockage : `std::map`.

### Modèle epoll
- **Edge-triggered** (`EPOLLET`).
- Sockets **non-bloquants**, lecture en boucle jusqu'à **`EAGAIN`**.

### Modèle io_uring
- Deux rings : **SQ** (Submission Queue) et **CQ** (Completion Queue) ; on y
  dépose des SQE (entrées de soumission) et on y lit des CQE (entrées de
  complétion).
- `accept` / `recv` / `send` soumis au ring.
- Batching des soumissions (un `io_uring_submit` par tour de boucle).
- Pointer tagging dans `user_data` (pas d'allocation par opération).
- Implémentation basique.

---

## 3. Protocole de benchmark

Outil : `redis-benchmark`. Serveur compilé en `-O3`.
Voir annexe.

---

## 4. Résultats

### Débit pipeliné (`-P 16`, `-c 50`, `-n 1M`)

| Modèle    | SET (req/s) | GET (req/s) |
|-----------|-------------|-------------|
| epoll     | 1 536 098 | 1 748 251 |
| io_uring  | 1 005 025 | 1 058 201 |

### Montée en connexions (`-c 2000`, `-n 1M`, sans pipeline)

| Modèle    | SET (req/s) | GET (req/s) | latence moy. |
|-----------|-------------|-------------|--------------|
| epoll     | 98 580 | 101 214 | 10,2 / 9,9 ms |
| io_uring  | 68 064 | 56 551 | 14,7 / 17,6 ms |

### Clés réparties (`-P 16`, `-r 100000`, `-n 1M`)

Les deux modèles ont été benchés avec le stockage `std::map`.

| Modèle (std::map) | SET (req/s) | GET (req/s) |
|-------------------|-------------|-------------|
| epoll     | 1 210 653 | 1 219 512 |
| io_uring  | 1 213 592 | 1 127 395 |



### perf stat (serveur, attaché pendant le benchmark `-c 2000`, ~23,5 s)

| Modèle    | context-switches | task-clock | CPUs utilisés |
|-----------|------------------|------------|---------------|
| epoll     | 106 760 | 14 526 ms | 0,618 |
| io_uring  | 44 682 | 25 900 ms | 0,706 |

> Sous VM, `perf` ne fournit pas les lignes `user`/`sys` ni `cycles`/`instructions`.

---

## 5. Comparaison


| Test | epoll | io_uring | Écart |
|------|-------|----------|-------|
| Pipeliné SET | 1 536 098 | 1 005 025 | epoll +53 % |
| Pipeliné GET | 1 748 251 | 1 058 201 | epoll +65 % |
| c2000 SET | 98 580 | 68 064 | epoll +45 % |
| c2000 GET | 101 214 | 56 551 | epoll +79 % |
| c2000 latence moy. | 10,2 / 9,9 ms | 14,7 / 17,6 ms | epoll plus bas |
| context-switches (c2000) | 106 760 | 44 682 | io_uring −58 % |
| r100k SET | 1 210 653 | 1 213 592 | égalité |
| r100k GET | 1 219 512 | 1 127 395 | epoll +8 % |

Faits :
- **epoll est plus rapide sur tous les tests** de débit et de latence.
- **io_uring réduit les context-switches** d'un facteur ~2,4 sur le c2000
  (44 682 contre 106 760), mais avec un débit inférieur.
- En **pipeliné** (CPU-bound), l'écart est le plus large (epoll +53 à +65 %).
- Sur **`-r 100000`** (pipeliné), les deux modèles sont quasi au même niveau
  (~1,2M req/s) : le débit est borné par le stockage, pas par le modèle d'I/O.
- `task-clock` io_uring plus élevé sur le c2000 (25 900 ms contre 14 526 ms)
  pour moins de requêtes servies.

---

## Annexe — script de benchmark

Paramètres :
- `-n` : nombre de requêtes
- `-P` : profondeur de pipelining
- `-c` : nombre de connexions parallèles
- `-r` : nombre de clés distinctes

```bash
#!/usr/bin/env bash
# bench.sh — build, lance le serveur, 3 benchmarks avec perf sur chacun.
# Usage: ./bench.sh <label>   (ex: ./bench.sh epoll)

set -e

LABEL="${1:-run}"
PORT=1234
OUTDIR="bench_results"
mkdir -p "$OUTDIR"

ulimit -n 100000

echo "=== Build (-O3) ==="
make

echo "=== Démarrage du serveur ==="
./server &
SERVER_PID=$!
sleep 1
trap "kill $SERVER_PID 2>/dev/null || true" EXIT

# $1 = nom du test, le reste = args redis-benchmark
run() {
    local name=$1; shift
    echo "=== $name ==="
    perf stat -p "$SERVER_PID" -- \
        redis-benchmark -h 127.0.0.1 -p $PORT "$@" \
        > "$OUTDIR/${LABEL}_${name}.txt" \
        2> "$OUTDIR/${LABEL}_${name}_perf.txt" || true
}

run pipeline -t set,get -n 1000000 -P 16 -c 50
run c2000    -t set,get -n 1000000 -c 2000
run r100k    -t set,get -n 1000000 -P 16 -r 100000

echo ""
echo "=== Résumé débit ==="
grep -H "throughput summary" "$OUTDIR/${LABEL}"_{pipeline,c2000,r100k}.txt

echo ""
echo "=== Résumé perf (par test) ==="
for t in pipeline c2000 r100k; do
    echo "--- $t ---"
    grep -E "context-switches|task-clock|seconds (user|sys)" \
        "$OUTDIR/${LABEL}_${t}_perf.txt"
done

echo ""
echo "Fini. Résultats dans $OUTDIR/ (préfixe: $LABEL)"
```