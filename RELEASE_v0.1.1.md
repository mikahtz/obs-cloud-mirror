# OBS Cloud Mirror v0.1.1

Actualización menor enfocada en estabilidad de audio por lienzo (especialmente al transmitir en Kick) y organización automática de VODs.

## Novedades

- **Pistas de audio independientes por lienzo:** ahora puedes configurar las pistas de audio (`1`–`6`) por separado para **Horizontal (OBS)** y **Vertical (Aitum Vertical)**.
- **Casilla de coincidencia automática por lienzo:** nueva checkbox en cada lienzo (*"Usar la misma pista del stream principal (OBS)"* y *"Usar la misma pista de Aitum Vertical"*) que detecta y reutiliza automáticamente la pista activa de cada salida (0% CPU adicional y evita el crash `c0000094` en Kick).
- **Carpeta automática en modo Ambas:** al seleccionar **Ambas (Horizontal + Vertical)**, el plugin crea (o reutiliza) automáticamente una subcarpeta llamada `VOD YYYY-MM-DD` dentro de tu carpeta destino en **Google Drive** o **Dropbox** y sube ahí ambos archivos.
- **Documentación:** añadido disclaimer en `README.md` sobre la selección de pista de audio al transmitir en Kick.

## Instalación

1. Cierra **OBS Studio** si está abierto.
2. Ejecuta `obs-cloud-mirror-setup-v0.1.1.exe` (o reemplaza los archivos usando el ZIP portable `obs-cloud-mirror-v0.1.1-windows-x64.zip`).
3. Abre OBS Studio y ve a **Herramientas → Cloud Mirror - Configuración...**.
