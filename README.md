# VLC 3.0.24 modificado

Versión de [VLC media player](https://www.videolan.org/) 3.0.24 para Windows de 64 bits, con cambios propios. No es una versión oficial de VideoLAN.

## Cambios respecto del VLC oficial

### Reproducción

- **Velocidad 2x con el mouse:** al mantener apretado el botón izquierdo sobre el video se reproduce a 2x. Al soltarlo vuelve a la velocidad anterior.
- **Miniaturas en la barra de tiempo:** al pasar el mouse por la barra se ve una miniatura del video en ese momento, junto con el tiempo. Funciona sólo con archivos locales. Al arrastrar se muestra sólo el tiempo.
- **Botón "Continuar":** queda visible 12 segundos en lugar de 6.

### Control por web

- **Sin contraseña:** el servidor web no la pide.
- **Interfaz nueva:** se reemplazó la original por [vlc-remote](https://github.com/inflamus/vlc-remote), sólo en inglés.
- **Archivo en reproducción:** la interfaz muestra el nombre del archivo que se está reproduciendo.
- **Botón "Poster":** busca en TMDB el póster de la película o serie y lo muestra, aunque ya haya uno.

> **Atención:** como no hay contraseña, cualquiera que llegue al puerto del servidor web puede controlar VLC. No conviene exponerlo fuera de la red local.

### Programa e instalador

- **Idioma:** el programa está sólo en inglés.
- **Ventana About:** muestra "(2x + thumbnails)" al lado de la versión.
- **Instalador:** se instala encima del VLC que haya y conserva la configuración. No está firmado, así que Windows puede mostrar un aviso. No incluye el plugin ActiveX.

## Compilar

Las instrucciones y los scripts están en [LEER.md](LEER.md).

## Licencia

La misma de VLC: ver [COPYING](COPYING) y [COPYING.LIB](COPYING.LIB). El README original es [README](README).
