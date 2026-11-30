#include "kernel/types.h"
#include "user/user.h"
#include "user/shm_test.h"

// 16 MiB unidireccionales por mecanismo y repeticion. Cinco repeticiones.
// Una sola pagina SHM reutilizada: el escritor espera ACK antes de modificarla.
#define BLOCK_BYTES 4096
#define WORDS       (BLOCK_BYTES / sizeof(uint))
#define ITERATIONS  4096
#define REPEATS     5
#define MIB         (1024UL * 1024UL)
#define TOTAL_BYTES ((uint64)BLOCK_BYTES * ITERATIONS)

enum mode { SIGNAL_ONLY, SHARED, PIPE_DATA };

// Buffers privados en BSS: no exceder la pila de usuario con bloques de 4 KiB.
static uint source[WORDS];
static uint received[WORDS];

static void
read_block(int fd, void *buf)
{
  int done = 0;
  // PIPESIZE es 512: read puede devolver menos de 4096 bytes.
  while (done < BLOCK_BYTES) {
    int n = read(fd, (char *)buf + done, BLOCK_BYTES - done);
    check(n > 0, "lectura completa de bloque");
    done += n;
  }
}

static void
write_block(int fd, const void *buf)
{
  int done = 0;
  while (done < BLOCK_BYTES) {
    int n = write(fd, (const char *)buf + done, BLOCK_BYTES - done);
    check(n > 0, "escritura completa de bloque");
    done += n;
  }
}

static uint
measure(enum mode mode)
{
  int forward[2], backward[2];
  char *page = 0;
  check(pipe(forward) == 0 && pipe(backward) == 0, "crear pipes");
  for (uint i = 0; i < WORDS; i++)
    source[i] = 0x38170000U ^ (i * 1009U);
  if (mode == SHARED)
    page = open_shared();
  int child = fork();
  check(child >= 0, "fork benchmark");
  if (child == 0) {
    close(forward[1]);
    close(backward[0]);
    if (mode == SHARED)
      page = open_shared();
    signal_peer(backward[1], 'R');
    for (uint iteration = 1; iteration <= ITERATIONS; iteration++) {
      if (mode == PIPE_DATA) {
        read_block(forward[0], received);
      } else {
        await_peer(forward[0], 'D');
        if (mode == SHARED)
          memmove(received, page, BLOCK_BYTES);
      }
      if (mode != SIGNAL_ONLY) {
        source[0] = iteration;
        // Verificar todos los bytes y la secuencia en ambos mecanismos.
        check(memcmp(received, source, BLOCK_BYTES) == 0, "datos benchmark");
      }
      signal_peer(backward[1], 'A');
    }
    if (mode == SHARED)
      check(shm_close(1) == 0, "cierre SHM hijo");
    close(forward[0]);
    close(backward[1]);
    exit(0);
  }

  close(forward[0]);
  close(backward[1]);
  await_peer(backward[0], 'R');
  // Fuera del intervalo: fork, apertura, inicializacion, cierre y wait.
  // Dentro: transferencia, verificacion completa y ACK por cada bloque.
  // SHARED tambien incluye una copia fuente -> SHM y otra SHM -> receptor.
  uint start = (uint)uptime();
  for (uint iteration = 1; iteration <= ITERATIONS; iteration++) {
    if (mode != SIGNAL_ONLY)
      source[0] = iteration;
    if (mode == PIPE_DATA) {
      write_block(forward[1], source);
    } else {
      if (mode == SHARED)
        memmove(page, source, BLOCK_BYTES);
      signal_peer(forward[1], 'D');
    }
    await_peer(backward[0], 'A');
  }
  uint elapsed = (uint)uptime() - start;
  wait_child(child);
  if (mode == SHARED)
    check(shm_close(1) == 0, "cierre SHM padre");
  close(forward[1]);
  close(backward[0]);
  return elapsed;
}

static uint
median(uint *values)
{
  uint sorted[REPEATS];
  memmove(sorted, values, sizeof(sorted));
  for (int i = 1; i < REPEATS; i++) {
    uint v = sorted[i];
    int j = i;
    while (j > 0 && sorted[j - 1] > v) {
      sorted[j] = sorted[j - 1];
      j--;
    }
    sorted[j] = v;
  }
  return sorted[REPEATS / 2];
}

static void
report_rate(const char *name, uint ticks)
{
  if (ticks == 0) {
    printf("%s: tiempo menor que un tick; rendimiento no resoluble\n", name);
    return;
  }
  // Tasa aproximada en centesimas de MiB/s, usando 10 ticks/s de este xv6.
  uint64 hundredths = TOTAL_BYTES * 1000 / ((uint64)ticks * MIB);
  printf("%s: %lu centesimas de MiB/s (tiempo total con ACK y validacion)\n",
         name, hundredths);
}

int
main(void)
{
  uint samples[3][REPEATS];
  printf("P05: bloque=%d bytes; iteraciones=%d; repeticiones=%d\n", BLOCK_BYTES,
         ITERATIONS, REPEATS);
  printf("P05: %lu bytes (%lu MiB) por mecanismo y repeticion\n", TOTAL_BYTES,
         TOTAL_BYTES / MIB);
  printf(
    "P05: uptime ~100 ms/tick; QEMU 3 CPU; resultados dependen del host\n");
  printf("P05: signal=solo tokens D/A; SHM=datos+tokens; pipe=datos+ACK\n");
  printf(
    "P05: apertura/cierre/fork fuera del tiempo; copias y validacion dentro\n");
  for (int rep = 0; rep < REPEATS; rep++) {
    // Rotar el orden para reducir el sesgo de ejecutar siempre un modo primero.
    for (int offset = 0; offset < 3; offset++) {
      int mode = (rep + offset) % 3;
      samples[mode][rep] = measure(mode);
    }
    printf("P05 rep=%d ticks: signal=%u SHM_total=%u pipe_total=%u\n", rep + 1,
           samples[SIGNAL_ONLY][rep], samples[SHARED][rep],
           samples[PIPE_DATA][rep]);
  }
  uint signal = median(samples[SIGNAL_ONLY]);
  uint shared = median(samples[SHARED]);
  uint piped = median(samples[PIPE_DATA]);
  printf("P05 medianas ticks: signal=%u SHM_total=%u pipe_total=%u\n", signal,
         shared, piped);
  printf("P05: signal se informa separado; no se resta como costo exacto\n");
  report_rate("SHM", shared);
  report_rate("pipe", piped);
  if (shared > 0 && piped > 0) {
    printf("P05 razon tiempo pipe/SHM: %lu centesimas\n",
           (uint64)piped * 100 / shared);
    if (shared < piped)
      printf("P05: menor tiempo total con SHM en esta carga medida\n");
    else if (shared > piped)
      printf("P05: menor tiempo total con pipes en esta carga medida\n");
    else
      printf("P05: empate a la resolucion disponible\n");
  }
  printf("P05 PASS: datos verificados en todas las repeticiones\n");
  exit(0);
}
