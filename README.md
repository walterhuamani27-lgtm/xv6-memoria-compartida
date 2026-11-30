# IS-380 — Memoria compartida en xv6-riscv

Proyecto final de Sistemas Operativos de la Universidad Nacional de San
Cristóbal de Huamanga. Implementa comunicación entre procesos mediante una
página física compartida de 4096 bytes y compara su uso con pipes de xv6.

## API y funcionamiento

```c
void *shm_open(int id);  // Dirección virtual o (void *)-1.
int shm_close(int id);  // 0 o -1.
```

Solo existe la región global `id = 1`. La primera apertura reserva una página
con `kalloc()` y la inicializa a cero. Cada proceso la mapea en `SHMVA`, con
permisos de usuario de lectura y escritura, sin ejecución. Todos los procesos
asociados usan la misma dirección física; la región queda fuera de `p->sz`.

Un spinlock protege la asignación, los mapeos y el contador de referencias.
Cada proceso mantiene como máximo una referencia: abrir de nuevo es
idempotente y requiere un solo cierre. Los identificadores inválidos y los
cierres sin asociación devuelven error sin modificar el contador.

El cierre retira la PTE mediante `uvmunmap(..., do_free=0)` y solo el gestor
libera la página física cuando el contador llega a cero. Una nueva apertura
posterior recibe una página limpia, aunque el asignador pueda reutilizar la
misma dirección física. Las páginas intermedias de la tabla se recuperan al
destruir la tabla del proceso.

El spinlock del gestor no sincroniza los datos escritos por los usuarios.
Las pruebas utilizan un protocolo de turnos con tokens por pipes y barreras
de memoria antes de publicar y después de recibir cada señal.

## Ciclo de vida y espacio virtual

- `fork`: no hereda la asociación. El hijo debe llamar a `shm_open(1)`;
  `uvmcopy` copia únicamente `[0, p->sz)`, por debajo de `SHMVA`.
- `exit`: retira la asociación antes de cerrar archivos y quedar zombi.
- `freeproc`: limpieza idempotente de respaldo antes de destruir la tabla;
  no decrementa otra vez si `exit` ya retiró la referencia.
- `exec`: cierra la asociación al confirmar la nueva imagen, sobre la tabla
  antigua. Si falla la carga, conserva la asociación anterior.
- Heap, segmentos ELF, pila y página de guarda no pueden invadir `SHMVA`.
  La asignación por demanda no crea una página privada en esa dirección.
- La PTE compartida se retira antes de `uvmfree`; este libera solo las páginas
  privadas. Se invalida el TLB local y xv6 también lo invalida en el trampoline.

## Componentes

| Archivos | Responsabilidad |
|---|---|
| `kernel/shm.c`, `kernel/shm.h` | Gestor, spinlock, referencias, mapeo y limpieza |
| `kernel/main.c`, `Makefile` | Inicialización, enlace y registro de pruebas |
| `kernel/syscall.h`, `kernel/syscall.c` | Syscalls 23 y 24, incluidas en el avance previo |
| `kernel/sysproc.c` | Wrappers de syscalls y límite de `sbrk` |
| `user/user.h`, `user/usys.pl` | API y stubs, incluidos en el avance previo |
| `kernel/proc.c`, `kernel/proc.h` | Estado por proceso y ciclo de vida |
| `kernel/memlayout.h` | Dirección reservada `SHMVA` |
| `kernel/vm.c`, `kernel/exec.c` | Límites, copia, liberación y carga de imágenes |
| `user/usertests.c` | Regresión `lazy_sbrk` ajustada al límite reservado SHMVA |
| `user/shm_test.h` | Comprobaciones, señales y barreras de las pruebas |
| `user/shm_p01.c` a `user/shm_p05.c` | Cinco pruebas reproducibles |

## Entorno y compilación

Se necesita GNU Make, GCC del host, Perl, `bc`, herramientas GCC/binutils para
RISC-V de 64 bits y `qemu-system-riscv64` versión 7.2 o posterior, según el
Makefile. Se verificó con GCC RISC-V 13.3.0, QEMU 8.2.2 y GNU Make 4.3.

En Ubuntu se pueden instalar las dependencias con:

```bash
sudo apt-get install build-essential gcc-riscv64-linux-gnu binutils-riscv64-linux-gnu qemu-system-misc perl bc
```

Desde la raíz del repositorio, cerrar primero cualquier QEMU que use
`fs.img` (**Ctrl+A**, luego **X**), y ejecutar:

```bash
make -B kernel/shm.o SHM_DEBUG=0
make -j2 kernel/kernel fs.img SHM_DEBUG=0
make qemu CPUS=3 SHM_DEBUG=0
```

El primer comando fuerza a desactivar trazas que pudieran quedar de una
compilación anterior. Make no detecta por sí solo cambios de `SHM_DEBUG`.
Para reconstruir todos los objetos sin borrar archivos:

```bash
make -B -j2 kernel/kernel fs.img SHM_DEBUG=0
```

Construir `fs.img` regenera el sistema de archivos de prueba; cerrar QEMU antes
de reconstruirlo. El arranque debe mostrar `init: starting sh` y el prompt `$`.

## Reproducir P01–P05

Ejecutar dentro del shell de xv6, en orden y con una sola prueba activa:

```text
shm_p01
shm_p02
shm_p03
shm_p04
shm_p05
```

| Prueba | Comprobación y resultado esperado |
|---|---|
| P01 | Visibilidad bidireccional de los 4096 bytes entre padre e hijo; apertura explícita del hijo; `P01 PASS` |
| P02 | Mensaje exacto entre dos procesos hermanos; los pipes solo llevan señales; `P02 PASS` |
| P03 | Cierre parcial, reapertura, página limpia, identificadores inválidos, cierres repetidos y limpieza en `exit`/`freeproc`/`exec`; `P03 PASS` |
| P04 | 1000 rondas con 1000 palabras verificadas en cada sentido, sin reutilizar el bloque antes del ACK; `P04 PASS` |
| P05 | Cinco mediciones por mecanismo, verificación completa de datos, medianas y tasas cuando el reloj lo permite; `P05 PASS` |

Las regresiones específicas se reproducen con `usertests lazy_sbrk`,
`usertests sbrkbugs` y `usertests exectest` dentro de xv6.
`sbrkbugs` provoca fallos de usuario deliberados; sus mensajes de `usertrap`
son esperados si la prueba termina con `OK` y `ALL TESTS PASSED`.

P03 también comprueba que `exec` fallido por exceso de argumentos para la pila
conserva la asociación y que una syscall rechaza un puntero a SHM ya cerrada.
La subopción `exec-check` es interna a esa prueba.

Para observar PA, referencias y liberación ejecutada después de `kfree()`:

```bash
make -B kernel/shm.o SHM_DEBUG=1
make -j2 kernel/kernel fs.img SHM_DEBUG=1
make qemu CPUS=3 SHM_DEBUG=1
```

Ejecutar `shm_p03` dentro de xv6. Deben verse dos asociaciones a la misma PA,
referencias que bajan de 2 a 1 y una línea `shm free ... refs=0` tras el último
cierre. Los PID y las direcciones pueden variar. Desactivar las trazas antes
del benchmark con los comandos de compilación normal.

## Metodología de P05

Cada repetición utiliza 4096 bloques de 4096 bytes: 16 MiB unidireccionales
por mecanismo, reutilizando una sola página SHM. Hay cinco repeticiones y
se rota el orden de los tres modos:

1. Solo señalización: tokens constantes D/A, sin transportar datos.
2. SHM: copia de fuente privada a SHM, señal D, copia a buffer privado del
   lector, validación de todos los bytes y ACK por pipe.
3. Pipes: bloque completo por pipe, lecturas parciales hasta completar los
   4096 bytes, la misma validación y ACK. El pipe de este xv6 tiene 512 bytes.

El tiempo incluye transferencia, copias, validación y coordinación; excluye
`fork`, inicialización, aperturas, cierres y `wait`. Una secuencia por bloque
permite detectar datos obsoletos. El costo de señalización se informa aparte
y no se resta como si fuera una constante exacta.

`uptime()` tiene resolución aproximada de 100 ms por tick en esta versión.
Las tasas usan 10 ticks/s y son aproximadas. Si un tiempo es cero no se calcula
su tasa. Se comparan medianas de tiempos totales, no el costo aislado del acceso
a memoria; no hay una garantía general de superioridad de SHM.

En la revisión final se obtuvieron estos resultados reales, en ticks:

| Repetición | Solo señales | SHM total | Pipes total |
|---|---:|---:|---:|
| 1 | 24 | 27 | 502 |
| 2 | 28 | 57 | 467 |
| 3 | 26 | 31 | 514 |
| 4 | 32 | 28 | 459 |
| 5 | 24 | 25 | 624 |
| Mediana | 26 | 28 | 502 |

El programa imprimió tasas de 5,71 MiB/s para SHM y 0,31 MiB/s para pipes
(truncadas a centésimas), y una razón de tiempos pipes/SHM de 17,92.
Estos valores describen esa ejecución en QEMU con tres CPU y pueden cambiar
con el host y la planificación. Cada ejecución imprime sus mediciones reales.

## Limitaciones y alcance de la revisión

- Una región global de una página, sin permisos por propietario, nombres,
  persistencia ni aislamiento entre procesos que conocen el identificador.
- Los usuarios deben coordinar sus accesos y dejar de usar el puntero al
  cerrar. Acceder directamente a una SHM cerrada es un acceso inválido.
- La política de TLB supone el modelo de xv6: un proceso no ejecuta varios
  hilos simultáneamente en distintos harts. No implementa shootdown remoto.
- Se revisaron las rutas de error de asignación y mapeo; las pruebas no
  inyectan fallos de `kalloc` ni agotan sistemáticamente la memoria física.
- Las pruebas funcionales son secuenciales y no sustituyen una prueba de
  estrés exhaustiva ni la suite completa de regresión de xv6.
- Los números del benchmark incluyen sincronización y validación, tienen
  cuantización por ticks y dependen del emulador y de la carga del host.

## Código original, atribución y licencia

La base es [xv6-riscv de MIT](https://github.com/mit-pdos/xv6-riscv), una
reimplementación educativa de Unix V6 para RISC-V. Se conservan sin cambios el
[README original](README), sus agradecimientos y la [licencia original](LICENSE).
El aviso de copyright identifica a Frans Kaashoek, Robert Morris, Russ Cox y
Massachusetts Institute of Technology, 2006–2024.

Las contribuciones a esta extensión deben atribuirse mediante cambios y commits
verificables. Este documento no asigna trabajo individual sin esa evidencia.
