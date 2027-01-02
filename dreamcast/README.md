# 3rd Strike en Dreamcast

El programa arcade de este repositorio (*Street Fighter III 3rd Strike*, 990512) compilado para la Dreamcast. No es una
reimplementación: es el código del arcade, decompilado, corriendo en el SH-4. La compilación arcade no cambia.

El repositorio **no trae ROMs** ni nada que salga de ellas. Los discos que armes contienen datos de las ROMs: no los
distribuyas.

## Armar el disco

Necesitas:

- **Docker.** Es lo único que hay que instalar. La imagen `kallistios/dc-kos-toolchain:15.1.0-dev-amd64` se baja sola la
  primera vez.
- **Unos 2 GB libres.**
- **Tus ROMs en `rom/`**, en la raíz del repositorio:

| Archivo | Para qué | |
|---|---|---|
| `sfiii3.zip` | gráficos | obligatorio |
| `sfiii3nr1.zip` | programa y sonido | obligatorio |
| `sfiii2.zip` | escenarios y música de 2nd Impact | opcional |
| `sfiii.zip` | escenarios de New Generation | opcional |

Desde la raíz:

    dreamcast/build.sh            # el disco para jugar
    dreamcast/build.sh todos      # normal, medidor y diagnóstico
    dreamcast/build.sh ayuda

Si tienes `make`: `make -C dreamcast` o `make -C dreamcast discos`. La primera vez tarda unos minutos.

Los discos quedan en `build/dreamcast/discos/` como `.cdi` (para grabar o emular) y `.elf` (para depurar).

| Disco | Para qué |
|---|---|
| `sf3-normal` | jugar |
| `sf3-medidor` | muestra tiempos y atrasos en una franja al pie |
| `sf3-diagnostico` | comprueba sus propias copias y muestra contadores; para buscar fallas |

Si agregas `sfiii2.zip` o `sfiii.zip` después de haber compilado, corre `dreamcast/build.sh limpiar` y compila de nuevo.

## Versión beta

Esto todavía se está probando. Los problemas se reportan en los issues de
<https://github.com/ez2torta/3rdstrike-dc>: qué pasó, con qué personajes, y si fue en consola (con qué cable) o en emulador.

## Sin Docker: el builder web

[`web/`](web/README.md) es una página estática que arma el mismo disco en el navegador, a partir de tus zips.
Está publicada en <https://ez2torta.github.io/3rdstrike-dc/>.

## Menú inicial

Al arrancar sale el aviso de beta (**A** o **Start** para seguir). Antes del juego salen los ajustes, en secciones. **L/R** (Z/C en palanca) cambia de sección; también se puede subir hasta la
fila de las secciones y usar izquierda/derecha. **Arriba/abajo** elige, **izquierda/derecha** cambia, **Start** juega.

| Sección | Opciones |
|---|---|
| INICIO | modo (arcade, ENTRENAMIENTO, EVENTO ESPECIAL, SURVIVAL), guardar en la memory card, valores por defecto |
| IMAGEN | frecuencia (59.94 o 59.60 Hz del arcade), señal de TV, tamaño, ancho de dibujo, scanlines, posición |
| SONIDO | volumen general, de la música y de los golpes y voces; salida, sonido en la demo |
| REGLAS | créditos, dificultad, daño, reloj, rounds, bonus stages, modo evento del arcade |
| MANDOS | configurar los botones de cada jugador apretándolos, probarlos, recorrido de la palanca analógica |
| AVANZADO | peleas solas y comparaciones de dibujo |

- Si hay cambios sin guardar y una memory card, Start pregunta antes: **A** los guarda, **Start** otra vez juega sin guardar.
- La frecuencia del arcade (59.60 Hz) se muestra primero y queda solo si aprietas **A**: no toda pantalla la acepta.
- **Y** apretado al arrancar ignora los ajustes guardados.

### Imagen según el cable

| Cable | Modo |
|---|---|
| VGA | 480p |
| RGB, S-Video, compuesto | 240p; 480i si mantienes **B** al arrancar |

## Controles

| Control | Golpes |
|---|---|
| X, Y, gatillo L (Z en palanca) | puños débil, medio, fuerte |
| A, B, gatillo R (C en palanca) | patadas débil, media, fuerte |
| Start | Start |
| Ambos gatillos + Start, y soltar | moneda |

Con gatillos + Start apretados, izquierda/derecha cambia el tamaño de la imagen y arriba/abajo las scanlines. Los botones
se pueden reasignar en el menú inicial.

Cada control se queda con su jugador: si uno se desconecta, el otro no ocupa su lugar, y se puede volver a enchufar en
cualquier puerto libre. En entrenamiento, evento y survival, desconectar un control en la pelea abre el menú. Direcciones opuestas a la vez
(izquierda y derecha, arriba y abajo) se anulan, como en una palanca.

## Entrenamiento

El control 1 elige a los dos peleadores. **Start** en la pelea abre el menú, de cuatro páginas (L/R
cambia de página). "GUARDAR OPCIONES" las deja en la memory card para la próxima vez, salvo el ejercicio y las grabaciones:

- **En pantalla:** cajas de golpe, medidor de cuadros (sale, activo, recupera, ventaja), historial de botones, daño, combo
  y mareo.
- **Rival:** parado, agachado, saltando, CPU, control 2 o grabación (900 cuadros); guardia, parry, escape de agarres,
  levantada.
- **Barras:** vida, barra de súper, mareo.
- **Posición:** volver al centro, ir a la esquina, guardar y cargar la situación.
- **Ejercicio de parry rojo:** dice si salió, o por cuántas imágenes fue temprano o tarde. Con KEN de rival "PARADO", él
  ataca solo; con otros, graba su ataque.
- **Momento 37:** el parry del Evo 2004. Al elegirlo, el juego te lleva a la selección con KEN (SA III) contra CHUN-LI
  (SA II); confirma con un golpe cada vez. Ella se acerca, espera un rato que no se puede adivinar y lanza la súper: hay que
  hacer parry a cada golpe (15 desde lejos, 17 de cerca; el último se puede hacer saltando) y después castigar. Cuenta los
  parries y los intentos completos seguidos.
- **Hit confirm:** con cualquier personaje. Haz un golpe normal; si entra, tira la súper, y si lo bloquea, no. El rival
  decide al azar en cada intento si bloquea. Cuenta los aciertos y los seguidos. Puede estar parado, agachado o saltando.
- **Antiaéreo:** el rival salta hacia ti y patea al bajar; hay que pegarle mientras está en el aire.
- **Castigo:** KEN, RYU o AKUMA de rival tiran un shoryuken: bloquéalo y pégale antes de que se recupere. Con otros rivales,
  graba tú un ataque suyo.
- **Escapar agarres:** el rival se acerca y agarra; aprieta golpe débil y patada débil juntos.
- **Otros:** avanzar un cuadro, escenario, música, extras de 2nd Impact.

Cargar la situación recupera posiciones, cámara, vida, súper y mareo, no lo que cada peleador estaba haciendo.

## Evento especial

Peleas entre dos controles o contra la CPU, eligiendo escenario (también al azar), música y rounds, con revancha o vuelta
a la selección. En la lista de música, **A** toca el tema elegido (solo en la selección de personajes). "PAUSA EN PELEA: NO" pide mantener Start 2 segundos, para que nadie pause sin querer. Los escenarios y la
música de 2nd Impact se pueden quitar de las listas.

En la lista de música están además los otros 12 temas de 2nd Impact, como "2I TEMA 1" a "2I TEMA 12": falta ponerles nombre.

Escenarios de 2nd Impact: San Francisco, Hong Kong, Londres, palacio rojo, aguas termales y barco pirata. No tienen
animaciones propias.

## Survival

Una pelea tras otra contra la CPU, a un round, con rivales al azar (sin Gill). Eliges peleador y super al empezar y los
mantienes; pasas a la siguiente con la vida que te quedó más un 30%. Al perder se muestra cuántas ganaste y tu mejor marca,
que queda en la memory card. El menú de pausa permite elegir escenario, música, volver a elegir peleador o salir.

## Probar el rendimiento

"Peleas solas" en el menú inicial hace que la consola juegue sola: 12 peleas pesadas (12 min), una por peleador (40 min),
todas (6 h) o "lo nuevo" (10 min: escenarios de 2nd Impact y New Generation, parry rojo, guardar y cargar, y las juezas).

Con el disco medidor, cada imagen lleva sus números también en un código de barras. De una grabación de la pantalla:

    python3 dreamcast/tools/perfread.py video.mp4 > medidor.txt      # necesita ffmpeg

Las columnas `late` y `time` cuentan las imágenes repetidas por atraso; `page`, las que esperaron al disco.

## Pruebas en PC

    dreamcast/build.sh probar          # las cortas: un minuto, más lo que tarde en compilar
    dreamcast/build.sh probar todo     # también las largas: unos 15 minutos

Una línea por prueba, y termina con error si alguna falla; los registros de las que fallan quedan en
`build/dreamcast/pruebas/`. Comprueban que el juego sea igual, cuadro a cuadro, al que conserva el orden de bytes del arcade; que
no haya accesos a memoria que la consola no perdona; que la imagen sea exacta; que las peleas no esperen al disco más que hoy (los topes están en `tools/probar.py`), y que
bonus, finales, survival y demás lleguen hasta donde deben. `-k texto` corre solo las que llevan ese texto en el nombre (o varios, con comas), y
`-j n` cuántas a la vez. La velocidad en la consola no se puede comprobar así: para eso está el disco medidor.

    dreamcast/build.sh pc


Arma `build/dreamcast/game-le`, el juego sin pantalla, para comprobar que un cambio no altera el juego ni el dibujo. Cómo se
usa: [`game/README.md`](game/README.md), "How it is checked".

## Estado

- Probado en una Dreamcast real en TV a 240p. En las pruebas con el medidor del 29-12-2026 (unos 20 minutos de pelea en
  total), se repitieron unas 2 de cada 10.000 imágenes y ninguna esperó al disco.
- Lo demás (otros cables, armar en otro computador, muchas combinaciones de opciones) está menos probado.
- Con algunas parejas al terminar el tiempo puede haber una breve espera al disco.
- Cinco parejas con Urien, con música de 2nd Impact en Londres o el palacio, pueden empezar tarde algunas voces.

## Qué hay en esta carpeta

| Carpeta | Qué es |
|---|---|
| `game/` | el port: detalles técnicos en [`game/README.md`](game/README.md) |
| `tools/` | los programas que preparan gráficos y sonido desde las ROMs, y las mediciones |
| `emu/` | Flycast sin pantalla en un contenedor (hay que ponerle el AppImage) |
| `proto/` | el primer prototipo, ya no se usa |

## Si algo falla

| Síntoma | Qué mirar |
|---|---|
| `Falta rom/...zip` | los nombres de los zips en `rom/` |
| `FALLÓ` al compilar | `build/dreamcast/build.log` |
| Pantalla roja en la consola | anota los números; `sh-elf-addr2line` los lee con el `.elf` del mismo disco |
| Sin imagen al arrancar | mantén **Y** para ignorar los ajustes guardados |

La licencia del código es la del repositorio (`LICENSE`, `NOTICE.md`).
