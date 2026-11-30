#include "kernel/types.h"
#include "user/user.h"
#include "user/shm_test.h"

#define PAGE_BYTES 4096

static char long_argument[1024];

static void
check_zero(uchar *page)
{
  for (int i = 0; i < PAGE_BYTES; i++)
    check(page[i] == 0, "pagina nueva inicializada a cero");
}

static void
lifecycle_checks(void)
{
  int ended[2];
  check(pipe(ended) == 0, "pipe limpieza exit");
  int child = fork();
  check(child >= 0, "fork limpieza exit");
  if (child == 0) {
    close(ended[0]);
    memset(open_shared(), 0x6b, PAGE_BYTES);
    // Sin shm_close. exit retira SHM antes de cerrar el extremo del pipe.
    exit(0);
  }
  close(ended[1]);
  char token;
  check(read(ended[0], &token, 1) == 0, "EOF tras limpieza exit");
  close(ended[0]);
  uchar *page = (uchar *)open_shared();
  check_zero(page); // Abrir antes de wait comprueba limpieza sin recoleccion.
  page[0] = 0x4d;
  wait_child(child); // freeproc no debe restar de nuevo la referencia del hijo.
  check(page[0] == 0x4d, "freeproc no invalida nueva referencia");
  check(shm_close(1) == 0, "cierre tras freeproc");
  // pipewrite devuelve -1 si copyin falla antes del primer byte. La consola
  // de xv6, en cambio, devuelve 0 bytes escritos para ese mismo error.
  check(pipe(ended) == 0, "pipe puntero retirado");
  check(write(ended[1], page, 1) == -1, "syscall rechaza mapeo retirado");
  close(ended[0]);
  close(ended[1]);

  child = fork();
  check(child >= 0, "fork limpieza exec");
  if (child == 0) {
    memset(open_shared(), 0x72, PAGE_BYTES);
    char *args[] = {"shm_p03", "exec-check", 0};
    exec("shm_p03", args);
    check(0, "exec exitoso esperado");
  }
  wait_child(child);

  page = (uchar *)open_shared();
  page[0] = 0x52;
  // Cinco argumentos de 1024 bytes exceden USERSTACK=1. El fallo ocurre
  // despues de construir la tabla candidata y debe conservar la SHM antigua.
  memset(long_argument, 'x', sizeof(long_argument) - 1);
  char *args[] = {long_argument, long_argument, long_argument,
                  long_argument, long_argument, 0};
  check(exec("shm_p03", args) == -1, "exec con pila insuficiente");
  check(shm_open(1) == page && page[0] == 0x52, "exec fallido conserva SHM");
  check(shm_close(1) == 0, "cierre tras exec fallido");
  printf(
    "P03 ciclo de vida: exit/freeproc y exec exitoso/fallido verificados\n");
}

static void
invalid_operations(void)
{
  int ids[] = {-1, 0, 2, 2147483647};
  for (uint i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
    check(shm_open(ids[i]) == (void *)-1, "abrir id invalido");
    check(shm_close(ids[i]) == -1, "cerrar id invalido");
  }
}

int
main(int argc, char **argv)
{
  if (argc == 2 && strcmp(argv[1], "exec-check") == 0) {
    check(shm_close(1) == -1, "exec exitoso retiro la asociacion");
    uchar *page = (uchar *)open_shared();
    check_zero(page);
    check(shm_close(1) == 0, "cierre nueva imagen exec");
    exit(0);
  }
  int to_child[2], to_parent[2];
  check(pipe(to_child) == 0 && pipe(to_parent) == 0, "crear pipes");
  invalid_operations();
  check(shm_close(1) == -1, "cerrar sin asociacion");
  uchar *page = (uchar *)open_shared();
  check(shm_open(1) == page, "apertura repetida idempotente");
  invalid_operations();
  memset(page, 0x5a, PAGE_BYTES);

  int child = fork();
  check(child >= 0, "fork");
  if (child == 0) {
    close(to_child[1]);
    close(to_parent[0]);
    check(shm_close(1) == -1, "hijo sin referencia heredada");
    page = (uchar *)open_shared();
    signal_peer(to_parent[1], 'R');
    await_peer(to_child[0], 'D');
    for (int i = 0; i < PAGE_BYTES; i++)
      check(page[i] == 0x5a, "pagina valida tras cierre del padre");
    page[0] = 0x31;
    page[PAGE_BYTES - 1] = 0x73;
    printf("P03 hijo: acceso a 4096 bytes valido tras cierre del padre\n");
    signal_peer(to_parent[1], 'A');
    await_peer(to_child[0], 'C');
    check(shm_close(1) == 0, "ultimo cierre hijo");
    check(shm_close(1) == -1, "doble cierre hijo");
    close(to_child[0]);
    close(to_parent[1]);
    exit(0);
  }

  close(to_child[0]);
  close(to_parent[1]);
  await_peer(to_parent[0], 'R');
  check(shm_close(1) == 0, "cierre padre con hijo asociado");
  check(shm_close(1) == -1, "doble cierre padre");
  signal_peer(to_child[1], 'D');
  await_peer(to_parent[0], 'A');
  page = (uchar *)open_shared();
  check(page[0] == 0x31 && page[PAGE_BYTES - 1] == 0x73,
        "reapertura conserva datos del hijo");
  check(shm_close(1) == 0, "cerrar reapertura padre");
  signal_peer(to_child[1], 'C');
  wait_child(child); // El hijo ya hizo el ultimo cierre antes de salir.
  close(to_child[1]);
  close(to_parent[0]);

  // Tras el ultimo cierre debe crearse una pagina limpia, sin datos antiguos.
  page = (uchar *)open_shared();
  check_zero(page);
  check(shm_close(1) == 0, "cerrar pagina nueva");
  check(shm_close(1) == -1, "cierre repetido pagina nueva");
  lifecycle_checks();
  printf("P03 PASS: otros usuarios intactos; reapertura limpia; errores -1\n");
  exit(0);
}
