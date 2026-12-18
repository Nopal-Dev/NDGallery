# NXGallery

Galería de capturas y clips para Nintendo Switch con CFW (Atmosphère). Muestra tu álbum en la consola, agrupado por día y por juego, y te deja pasar fotos y clips al celular o a la PC escaneando un código QR.

*A screenshot and clip gallery for Nintendo Switch homebrew. Browse your album on the console and send files to your phone or PC with a QR code.*

## Funciones

- Galería en cuadrícula, agrupada por día, con pestañas **Todo / Capturas / Videos / Juegos**.
- Carga por partes: al abrir carga 10 elementos (configurable) y carga más al llegar al final.
- Visor a pantalla completa con zoom (ZL/ZR) y desplazamiento con el stick.
- **Reproductor de clips** con sonido: pausa (A), adelantar o regresar 5 segundos (cruceta) y barra de progreso.
- **Actualizaciones desde la app**: al abrir, NXGallery revisa si hay una versión nueva en GitHub y te ofrece instalarla; se reinicia sola al terminar. También puedes buscar desde Ajustes.
- Selección múltiple (Y) para compartir varios elementos.
- **Compartir**: servidor web local con QR, PIN y una página pensada para celular; descarga individual o de varios archivos, con nombres como `Island_Life_2026-12-18_14-37-03.jpg`.
- **Ajustes**: buscar actualizaciones (automático y "buscar ahora"), idioma (inglés / español), tema claro u oscuro, color principal (8 colores), elementos al iniciar, columnas, orden, agrupar por día, PIN y formato de nombre de archivo. Se guardan en `sd:/config/NXGallery/settings.ini`.

## Instalación

1. Descarga `NXGallery.nro` de la [última versión](https://github.com/Nopal-Dev/NXGallery/releases/latest) y cópialo a `sd:/switch/` en tu tarjeta SD.
2. Abre el Homebrew Menu. Para tener más memoria, ábrelo **manteniendo R al iniciar un juego** (modo aplicación) en lugar de desde el Álbum.
3. Abre NXGallery.

## Controles

| Botón | Acción |
| --- | --- |
| L / R | Cambiar de pestaña (en el visor: anterior / siguiente) |
| Cruceta ◀ ▶ (clip) | Regresar / adelantar 5 segundos |
| A | Abrir / marcar |
| Y | Modo de selección |
| X | Compartir por QR |
| − | Ajustes |
| + | Salir |
| ZL / ZR | Zoom en el visor |
| B | Atrás |

También funciona con la pantalla táctil: toca para abrir y arrastra para desplazarte.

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

GitHub Actions compila el `.nro` y, si esa versión todavía no existe, crea la release `v0.3.0` con el `.nro` adjunto. Las Switch con NXGallery la detectan al abrir la app.

Versión de prueba para PC (sin Switch; usa un álbum de ejemplo y guarda capturas de pantalla en `pc/out/`):

```
python3 pc/make_samples.py
make -f pc/Makefile
./pc/nxgallery_pc
```

Si editas `web/index.html`, regenera `source/web_page.h` con `python3 tools/embed_html.py`.

## Licencia

MIT. Incluye [FFmpeg](https://ffmpeg.org) (LGPL 2.1, compilado sin componentes GPL) y [mbedtls](https://github.com/Mbed-TLS/mbedtls) (Apache 2.0), y usa [stb](https://github.com/nothings/stb) (dominio público / MIT) y [QR Code generator](https://github.com/nayuki/QR-Code-generator) de Project Nayuki (MIT).
