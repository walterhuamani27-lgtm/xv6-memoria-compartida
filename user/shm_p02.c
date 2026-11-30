#include "kernel/types.h"
#include "user/user.h"
#include "user/shm_test.h"

struct message {
  int writer_pid;
  int length;
  char text[128];
};

static const char expected[] =
  "Hola proceso B: mensaje de A mediante memoria compartida.";

int
main(void)
{
  int to_reader[2], to_writer[2];
  check(pipe(to_reader) == 0 && pipe(to_writer) == 0, "crear pipes");
  // El coordinador nunca abre SHM. A y B son procesos distintos que abren
  // explicitamente la region; ambos se crean antes de publicar el mensaje.
  int writer = fork();
  check(writer >= 0, "fork escritor");
  if (writer == 0) {
    close(to_reader[0]);
    close(to_writer[1]);
    struct message *m = (struct message *)open_shared();
    await_peer(to_writer[0], 'R');
    m->writer_pid = getpid();
    m->length = sizeof(expected);
    memmove(m->text, expected, sizeof(expected));
    printf("P02 A pid=%d: escribio mensaje en SHM\n", getpid());
    signal_peer(to_reader[1], 'D');
    // Conservar una referencia hasta que el lector confirme el consumo.
    await_peer(to_writer[0], 'A');
    check(shm_close(1) == 0, "cierre escritor");
    close(to_reader[1]);
    close(to_writer[0]);
    exit(0);
  }

  int reader = fork();
  if (reader < 0) {
    kill(writer);
    wait(0);
    check(0, "fork lector");
  }
  if (reader == 0) {
    close(to_reader[1]);
    close(to_writer[0]);
    struct message *m = (struct message *)open_shared();
    signal_peer(to_writer[1], 'R');
    await_peer(to_reader[0], 'D');
    check(m->writer_pid == writer && m->writer_pid != getpid(), "PID escritor");
    check(m->length == sizeof(expected), "longitud del mensaje");
    // Incluye el terminador: no imprimir una cadena sin comprobar su limite.
    check(memcmp(m->text, expected, sizeof(expected)) == 0,
          "contenido del mensaje");
    printf("P02 B pid=%d: leyo de A pid=%d: %s\n", getpid(), m->writer_pid,
           m->text);
    check(shm_close(1) == 0, "cierre lector");
    signal_peer(to_writer[1], 'A');
    close(to_reader[0]);
    close(to_writer[1]);
    exit(0);
  }

  close(to_reader[0]);
  close(to_reader[1]);
  close(to_writer[0]);
  close(to_writer[1]);
  // wait puede devolver cualquiera de los dos hijos primero.
  int status = -1;
  int first = wait(&status);
  check((first == writer || first == reader) && status == 0, "primer hijo");
  wait_child(first == writer ? reader : writer);
  printf("P02 PASS: mensaje exacto recibido; pipes solo para sincronizacion\n");
  exit(0);
}
