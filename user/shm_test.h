#ifndef SHM_TEST_H
#define SHM_TEST_H

// Helpers de pruebas: los pipes solo transportan tokens constantes de control.
// Los mensajes y patrones comprobados se transmiten exclusivamente por SHM.
static void
check(int ok, const char *what)
{
  if (!ok) {
    fprintf(2, "FAIL pid=%d: %s\n", getpid(), what);
    exit(1); // exit tambien limpia una referencia SHM si la prueba falla.
  }
}

static char *
open_shared(void)
{
  char *page = shm_open(1);
  check(page != (void *)-1, "shm_open(1)");
  return page;
}

static void
signal_peer(int fd, char token)
{
  // Publicar los datos antes del token, incluso entre harts RISC-V distintos.
  __sync_synchronize();
  check(write(fd, &token, 1) == 1, "enviar token");
}

static void
await_peer(int fd, char expected)
{
  char token = 0;
  check(read(fd, &token, 1) == 1 && token == expected, "recibir token");
  __sync_synchronize();
}

static void
wait_child(int expected)
{
  int status = -1;
  check(wait(&status) == expected && status == 0, "estado del hijo");
}

#endif
