# NDGallery: galería de capturas y clips para Nintendo Switch (homebrew)

> Antes se llamaba **NXGallery**. Si ya la tenías instalada, se actualiza sola al nombre nuevo y conserva tus ajustes.

**NDGallery** es una app homebrew gratuita y de código abierto para **Nintendo Switch con CFW (Atmosphère)**. Te deja ver tus **capturas de pantalla y clips de video** del álbum en una galería rápida y bonita, ordenada por día y por juego, y **pasarlas al celular o a la PC sin cables escaneando un código QR**. No hace falta sacar la tarjeta SD, ni usar redes sociales, ni instalar nada en el celular.

*NDGallery is a free, open source Nintendo Switch homebrew app (.nro) for Atmosphère CFW. Browse your album screenshots and video clips by day and by game, play clips with sound, and transfer screenshots and videos to your phone or PC over Wi‑Fi with a QR code, without removing the SD card. English and Spanish.*

<p align="center">
  <img src="docs/galeria.jpg" width="49%" alt="Galería de capturas de NDGallery en Nintendo Switch">
  <img src="docs/compartir.jpg" width="49%" alt="Pasar capturas de la Switch al celular con código QR">
</p>
<p align="center">
  <img src="docs/clip.jpg" width="32%" alt="Reproductor de clips de video de la Switch">
  <img src="docs/visor.jpg" width="32%" alt="Visor de capturas con zoom">
  <img src="docs/ajustes.jpg" width="32%" alt="Ajustes de NDGallery">
</p>

## Funciones

- Galería en cuadrícula, agrupada por día, con pestañas **Todo / Capturas / Videos / Juegos**. Lee el álbum de la memoria interna y de la SD.
- Carga por partes: al abrir carga 10 elementos (configurable) y carga más al llegar al final.
- Visor a pantalla completa con zoom (ZL/ZR o pellizco), desplazamiento con el stick o con el dedo, doble toque y deslizar para pasar de foto.
- **Reproductor de clips** con sonido: pausa (A), adelantar o regresar 5 segundos (cruceta), barra de progreso y datos de rendimiento (Y).
- **Pasar fotos y videos al celular o a la PC por QR**: servidor web local con PIN y una página pensada para celular; descarga una o varias, con nombres como `Island_Life_2026-12-18_14-37-03.jpg`.
- **Abrir el juego desde su captura** con el botón +.
- Hora y batería en la barra superior.
- Recuerda dónde te quedaste (pestaña, juego y foto) al volver a abrirla.
- **Se actualiza sola**: al abrir revisa si hay versión nueva en GitHub y te ofrece instalarla.
- **Ajustes**: idioma (inglés / español), tema claro u oscuro, color principal (8 colores), elementos al iniciar, columnas, orden, agrupar por día, PIN y formato de nombre de archivo. Se guardan en `sd:/config/NDGallery/settings.ini`.

## Instalación

### Lo que necesitas

- Una Nintendo Switch con **CFW Atmosphère** y el **Homebrew Menu** (hbmenu), que viene con Atmosphère.
- Para pasar archivos al celular o a la PC: que la Switch y el otro dispositivo estén en el **mismo Wi‑Fi**.

### Pasos

1. Descarga **`NDGallery.nro`** de la [última versión](https://github.com/Nopal-Dev/NDGallery/releases/latest).
2. Copia el archivo a la carpeta **`/switch/`** de tu tarjeta SD. Puede quedar como `sd:/switch/NDGallery.nro` o dentro de su propia carpeta, `sd:/switch/NDGallery/NDGallery.nro`.
3. Vuelve a meter la SD a la Switch y enciéndela con Atmosphère.
4. Abre el Homebrew Menu **manteniendo presionado R al iniciar cualquier juego** (modo aplicación). También abre desde el ícono del Álbum (modo applet), pero así tiene menos memoria, los clips se ven peor y no puedes abrir juegos desde la galería.
5. Elige **NDGallery** en la lista.

### Pasar capturas al celular o a la PC

1. Selecciona las capturas o clips con **Y** (o abre uno) y presiona **X**.
2. Escanea el **QR** con la cámara del celular, o escribe la dirección que aparece en el navegador de la PC.
3. Escribe el **PIN** que muestra la Switch y descarga.

### Actualizar

No tienes que hacer nada: si la Switch tiene internet, NDGallery te avisa al abrir cuando hay una versión nueva y la instala con un botón. También puedes buscar a mano en **Ajustes → Buscar ahora**, o repetir los pasos de instalación con el `.nro` nuevo.

### Desinstalar

Borra `NDGallery.nro` (o `NXGallery.nro`, si la instalaste antes del cambio de nombre) de `sd:/switch/` y, si quieres quitar también los ajustes, la carpeta `sd:/config/NDGallery/`. La app no modifica ni borra nada de tu álbum.

### Problemas comunes

- **No aparece en el Homebrew Menu**: revisa que el archivo termine en `.nro` y esté dentro de `sd:/switch/`.
- **Los clips van a tirones**: ábrela manteniendo R al iniciar un juego en lugar de desde el Álbum.
- **El celular no abre la página**: revisa que los dos estén en el mismo Wi‑Fi y que no sea una red de invitados que aísla los dispositivos.

## Controles

| Botón | Acción |
| --- | --- |
| L / R | Cambiar de pestaña (en el visor: anterior / siguiente) |
| Cruceta ◀ ▶ (clip) | Regresar / adelantar 5 segundos |
| A | Abrir / marcar |
| Y | Modo de selección |
| X | Compartir por QR |
| − | Ajustes |
| + | Salir (en el visor: abrir el juego de esa captura) |
| ZL / ZR | Zoom en el visor |
| B | Atrás |

Con la pantalla táctil: toca para abrir y arrastra para desplazarte. En el visor, pellizca para hacer zoom, arrastra para moverte, haz doble toque para acercar o alejar y desliza para pasar de foto.

## Limitaciones conocidas

- Los clips se decodifican por software; la app sube la velocidad del CPU mientras reproduce.
- Compartir requiere que la Switch y el celular estén en el mismo Wi‑Fi.

## Compilar

Requiere devkitPro con devkitA64 y libnx. FFmpeg (solo H.264/AAC, LGPL) y mbedtls se compilan con el script incluido, usando los mismos parches que los paquetes oficiales de devkitPro:

```
./tools/build_deps.sh "$PWD/.deps"
make DEPS="$PWD/.deps"
```

## Publicar una versión

1. Sube `APP_VERSION` en `source/common.h` y en el `Makefile` (por ejemplo a `0.3.0`).
2. Escribe los cambios en `RELEASE_NOTES.md` (la app muestra este texto al ofrecer la actualización).
3. Haz push a `main`.

GitHub Actions compila el `.nro` y, si esa versión todavía no existe, crea la release `v0.3.0` con el `.nro` adjunto. Las Switch con NDGallery la detectan al abrir la app.

Versión de prueba para PC (sin Switch; usa un álbum de ejemplo y guarda capturas de pantalla en `pc/out/`):

```
python3 pc/make_samples.py
make -f pc/Makefile
./pc/nxgallery_pc
```

Si editas `web/index.html`, regenera `source/web_page.h` con `python3 tools/embed_html.py`.

## Licencia

MIT. Incluye [FFmpeg](https://ffmpeg.org) (LGPL 2.1, compilado sin componentes GPL) y [mbedtls](https://github.com/Mbed-TLS/mbedtls) (Apache 2.0), y usa [stb](https://github.com/nothings/stb) (dominio público / MIT) y [QR Code generator](https://github.com/nayuki/QR-Code-generator) de Project Nayuki (MIT).
