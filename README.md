# MemLab - Memory Management Visualiser

A C++ core (allocation, paging + TLB, page replacement), a Node.js backend (login + PostgreSQL) and a plain web page.
The whole project starts with ONE command.

## 1. Install Docker

- **Windows:** install Docker Desktop (choose the WSL 2 option), start it, and wait until it says "running".
- **Ubuntu:**
  ```
  sudo apt install docker.io docker-compose-v2
  sudo usermod -aG docker $USER
  ```
  Then close and reopen the terminal.

## 2. Run

```
cd memlab
docker compose up --build
```
The first build takes a few minutes. When you see `MemLab running on port 3000`, open
**http://localhost:3000**

Demo login: `demo@memlab.test` / `Demo1234`

## 3. Stop

```
docker compose down
```
(Add `-v` to also delete the saved database data.)

## 4. Smoke test

With the app running, open a second terminal in the `memlab` folder:
```
chmod +x smoke_test.sh
./smoke_test.sh
```
It needs only `bash` and `curl` (no `jq`). Every line should say PASS.

## 5. Test the C++ core alone

The file `example.json` is included. Run:
```
docker compose run --rm -T app /app/core/memlab < example.json
```
or with an echo command:
```
echo '{"mode":"paging","page_size":1000,"page_table":[5,2,-1,7],"logical_addresses":[0,1500,2500]}' | docker compose run --rm -T app /app/core/memlab
```
The core prints one line of JSON. (`-T` is needed so Docker accepts piped input.)
Request formats: see the three modes `allocation`, `paging`, `replacement` in `core/main.cpp`.

Without Docker (Linux, needs `g++`, `make`, `nlohmann-json3-dev`): `make -C core` then `./core/memlab < example.json`.

## 6. Common problems

- **Port 3000 or 5432 is busy:** stop the other program, or change the left number in `ports:` in `docker-compose.yml` (for example `"3001:3000"`, then open http://localhost:3001). The database port is not published, so 5432 should not clash.
- **"Cannot connect to the Docker daemon" / Docker not running:** start Docker Desktop (Windows) or run `sudo systemctl start docker` (Ubuntu).
- **permission denied on Ubuntu:** you did not run `sudo usermod -aG docker $USER` and reopen the terminal.
- **See the logs:** `docker compose logs -f app` (database: `docker compose logs -f db`).
- **Start from zero:** `docker compose down -v` then `docker compose up --build`.

## Notes

- The core reserves memory with `mmap()` and always frees it with `munmap()` (see `MmapRegion` in `core/main.cpp`).
- The backend starts the core with `child_process.spawn` (no shell), sends JSON on stdin and reads JSON from stdout.
- With `tlb_size` 0 (no TLB), every valid translation counts as a TLB miss.
