# Builder web

Una página que arma el disco en el navegador de quien la usa, con sus propias ROMs. Es un sitio estático: sirve en GitHub
Pages o en cualquier servidor de archivos, y nada se sube.

## Hacer el sitio

Necesitas Docker y los cuatro zips en `rom/` (`sfiii3`, `sfiii3nr1`, `sfiii2`, `sfiii`). Desde la raíz:

    python3 dreamcast/web/hacer.py

Queda en `build/dreamcast/web/`. La primera vez baja Pyodide (Python para el navegador) de su página de versiones.
Para probarlo: `python3 -m http.server -d build/dreamcast/web` y abre <http://localhost:8000>.

Hay que rehacerlo cada vez que cambia el juego.

## Cómo funciona

`hacer.py` arma el disco como `build.sh`, una vez por cada combinación de juegos opcionales, con y sin el medidor, y le saca todo lo que viene de
las ROMs: gráficos (`GFX.BIN`), patrones de los personajes (`CGCHAR.BIN`) y dos tablas que van dentro del programa. Eso es
la plantilla. La página corre las mismas herramientas de `../tools` con las ROMs del visitante, rellena la plantilla y
recalcula los códigos de corrección de los sectores. El disco sale idéntico, byte a byte, al armado con Docker; la página lo
comprueba con una suma.

## Qué publica el sitio

Las plantillas **no** traen gráficos ni sonido de las ROMs. **Sí** traen el programa compilado, que es el código y las tablas
del arcade decompilados: es de Capcom, igual que lo que ya está en este repositorio. Quien lo publique asume que Capcom puede
pedir que se baje.
