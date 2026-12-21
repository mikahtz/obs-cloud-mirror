# OBS Cloud Mirror — v0.1 (Lanzamiento inicial)

Plugin para **OBS Studio 33 (Windows x64)** que intercepta la misma señal ya codificada que OBS está transmitiendo (**Horizontal**, **Aitum Vertical** o **Ambas**) y la respalda directamente en **Google Drive** o **Dropbox** en memoria RAM — **sin iniciar una tercera instancia de encoder**.

## ¿Qué incluye esta versión v0.1?

### Funciones principales
- **Intercepción sin re-codificación (*Zero Re-encode*)**: salida `obs_output_info` (`OBS_OUTPUT_AV | OBS_OUTPUT_ENCODED`) que comparte el mismo `obs_encoder_t*` del directo activo.
- **Selector de señal**:
  - **Horizontal** (programa principal de OBS).
  - **Vertical** (detección automática del canvas de **Aitum Vertical**).
  - **Ambas** en paralelo (dos subidas independientes).
- **Multi-pista de audio con checkboxes (Pistas 1 a 6)**: similar al mezclador nativo de OBS. Reutiliza encoders de audio activos cuando coinciden (0 % CPU extra).
- **Muxing en memoria RAM**: genera **Fragmented MP4 (`.mp4`)** o **Matroska (`.mkv`)** al vuelo con FFmpeg `AVIOContext` sin llenar el disco local.
- **Buffer acotado con backpressure**: si la red se cae temporalmente, el directo nunca se congela.
- **Reintentos automáticos con *exponential backoff***.
- **Carpeta destino configurable**: ruta remota para Dropbox y soporte de **Folder ID o URL completa** para Google Drive.
- **Plantillas de nombre con presets y vista previa en vivo** (`{kind}`, `{date}`, `{time}`).
- **Dock acoplable en vivo**: muestra proveedor, señal (`H`/`V`), pistas, MB subidos, velocidad (`kbps`), uso de RAM y badge `(0 re-encode)`.

### Seguridad y arquitectura
- **OAuth 2.0 + PKCE** con botón directo de **Iniciar sesión** en el navegador (callback local `http://127.0.0.1:53682/callback`).
- **Proxy OAuth en Cloudflare Workers** para Google Drive: el binario `.dll` **no incluye ningún `client_secret`**.
- **Tokens cifrados localmente** con **Windows DPAPI** (`CryptProtectData`).
- **WinHTTP nativo** (sin DLLs adicionales externas).
- **Identidad visual SSuite original** (logo e iconos procedurales libres de derechos).

## Instalación sencilla (Windows x64)
1. **Recomendado (instalador `.exe`)**: descarga **`obs-cloud-mirror-setup-v0.1.exe`**, cierra **OBS Studio**, ejecútalo y sigue el asistente (incluye desinstalador automático en *Aplicaciones instaladas*).
2. **Alternativa portable (`.zip`)**: descarga **`obs-cloud-mirror-v0.1-windows-x64.zip`**, descomprímelo, cierra OBS Studio y haz doble clic en `Instalar.bat`.
3. Abre OBS Studio y ve a **Herramientas → Cloud Mirror - Configuración...**.
   *(También puedes activar el panel en **Paneles → Cloud Mirror**).*

## Requisitos
- Windows 10 / 11 (64-bit)
- OBS Studio **33.x** (x64)

## Transparencia y licencia
- **Licencia**: GPL-2.0 (`LICENSE`).
- Desarrollado con asistencia de IA (Google Antigravity) y probado localmente en OBS Studio 33.0.3.
- Web y documentación: https://mikahtz.github.io/obs-cloud-mirror/
