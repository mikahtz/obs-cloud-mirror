# OBS Cloud Mirror v0.1.3

Corrección de subida dual (Horizontal + Aitum Vertical), nombres diferenciados dentro de la carpeta `VOD <fecha>` y cancelación de archivos vacíos.

## Novedades

- **Reintento automático para ambos lienzos:** si Horizontal o Aitum Vertical aún está conectando al servidor RTMP al iniciar el directo (p. ej. handshake de Restream de 4–6s), el plugin reintenta cada segundo hasta por **30 segundos** y los une en la misma carpeta `VOD YYYY-MM-DD`.
- **Nombres diferenciados en modo Ambas:** dentro de la carpeta `VOD YYYY-MM-DD`, los archivos ahora se guardan como:
  - `VOD horizontal YYYY-MM-DD.mp4` (o `.mkv`)
  - `VOD vertical YYYY-MM-DD.mp4` (o `.mkv`)
- **Sin archivos vacíos de 1 KB:** si una captura se detiene con `0` paquetes multimedia, se cancela la sesión en lugar de finalizar un archivo vacío en la nube.
- **Panel/Dock actualizado:** muestra las pistas de audio configuradas por lienzo (`H:2 V:4`, `OBS`, `Aitum`, etc.).
- **Compilación limpia completa:** recompilados todos los módulos desde cero para evitar desajustes de `PluginConfig` (`0xC0000374`).

## Instalación

1. Cierra **OBS Studio** si está abierto.
2. Ejecuta `obs-cloud-mirror-setup-v0.1.3.exe` (o reemplaza los archivos usando `obs-cloud-mirror-v0.1.3-windows-x64.zip`).
3. Abre OBS Studio y ve a **Herramientas → Cloud Mirror - Configuración...**.
