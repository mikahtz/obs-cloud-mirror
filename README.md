# OBS Cloud Mirror — Backup en la Nube sin Re-codificación

Plugin para **OBS Studio** (C++17 / Qt6 / libobs / FFmpeg) diseñado especialmente para PCs de bajos recursos. Intercepta directamente la señal **ya codificada** que OBS está transmitiendo (horizontal del programa principal, vertical de **Aitum Vertical**, o ambas simultáneamente) y la sube por bloques directamente a **Dropbox**, **Google Drive** o **Microsoft OneDrive** — **sin ejecutar un tercer encoder de video**.

## Características principales

- **Cero encoder extra de video (Zero Re-encode)**: Registra una salida personalizada `obs_output_info` con `OBS_OUTPUT_ENCODED | OBS_OUTPUT_AV` que comparte el mismo `obs_encoder_t*` del directo activo.
- **Soporte Horizontal, Vertical (Aitum Vertical) o Ambas**:
  - `Horizontal`: intercepta la salida principal (`obs_frontend_get_streaming_output()`).
  - `Vertical`: detecta automáticamente la salida activa de Aitum Vertical (`vertical-canvas`) mediante `obs_enum_outputs()` y un filtro configurable.
  - `Ambas`: crea dos sesiones independientes en paralelo (un archivo por señal).
- **Selector de pista de audio (Pista 1 a 6)**:
  - Reutiliza el encoder de audio ya activo en OBS si la pista coincide (0 % CPU extra).
  - Solo si eliges una pista no codificada por ningún output activo, crea un encoder AAC ligero de respaldo.
- **Muxing en memoria (sin llenar el disco local)**: Usa `AVIOContext` de FFmpeg para generar **Fragmented MP4 (`.mp4`)** o **Matroska (`.mkv`)** al vuelo y enviarlo a un `ChunkBuffer` acotado en RAM. Si el internet cae brevemente, el directo **nunca** se congela.
- **OAuth 2.0 + PKCE para los 3 servicios**:
  - **Dropbox** (`/2/files/upload_session/*`)
  - **Google Drive** (`uploadType=resumable`, bloques alineados a 256 KiB)
  - **Microsoft OneDrive** (`createUploadSession`, bloques alineados a 320 KiB)
  - Tokens almacenados cifrados con **Windows DPAPI** (`CryptProtectData`).
- **Panel (Dock) en vivo**: Muestra proveedor activo, señal (`H`/`V`), pista, MB subidos, velocidad (`kbps`), uso de RAM y badge `(0 re-encode)`.

## Arquitectura

```text
src/
├── plugin-main.cpp                 # Registro del módulo, eventos OBS y UI
├── core/
│   ├── types.hpp                   # Enums, configuración y telemetría
│   ├── chunk-buffer.hpp/.cpp       # Buffer circular en RAM alineado por proveedor
│   ├── config-manager.hpp/.cpp     # Persistencia JSON + cifrado Windows DPAPI
│   ├── signal-router.hpp/.cpp      # Descubrimiento Horizontal / Aitum Vertical + audio
│   ├── stream-interceptor.hpp/.cpp # obs_output_info (OBS_OUTPUT_ENCODED)
│   ├── stream-muxer.hpp/.cpp       # Muxer FFmpeg AVIOContext (fMP4 / MKV)
│   └── upload-pipeline.hpp/.cpp    # Hilo de subida asíncrono con reintentos (backoff)
├── cloud/
│   ├── http-client.hpp/.cpp        # WinHTTP nativo (sin DLLs extra en Windows)
│   ├── oauth-manager.hpp/.cpp      # Flujo OAuth 2.0 + PKCE loopback (:53682)
│   ├── cloud-provider.hpp          # Interfaz común de subida por bloques
│   ├── dropbox-provider.hpp/.cpp
│   ├── gdrive-provider.hpp/.cpp
│   └── onedrive-provider.hpp/.cpp
└── ui/
    ├── cloud-mirror-dialog.hpp/.cpp # Ventana de configuración (Herramientas)
    └── cloud-mirror-dock.hpp/.cpp   # Dock compacto de estado en vivo
```

## Pruebas unitarias del núcleo (sin necesitar SDK de OBS)

```powershell
cmake --preset unit-tests
cmake --build --preset unit-tests
ctest --test-dir build_tests --output-on-failure
```

## Compilar el plugin `.dll` para Windows (OBS Studio 33)

Requisitos: Visual Studio 2022 (Desktop development with C++), CMake ≥ 3.28, Qt6, FFmpeg dev y headers/libs de `libobs` + `obs-frontend-api` (por ejemplo vía `obs-plugintemplate`).

```powershell
.\scripts\build-windows.ps1 -ObsBuildDir "C:\ruta\a\obs-deps" -InstallToProgramData
```

El instalador copia el binario y las traducciones a:
`C:\ProgramData\obs-studio\plugins\obs-cloud-mirror\`

## Configuración de OAuth 2.0 (una sola vez)

Al crear tu app OAuth en la consola del servicio elegido, registra esta URL de redirección:

```text
http://127.0.0.1:53682/callback
```

1. **Google Cloud Console (Google Drive)**: Tipo *Desktop App*, habilita *Google Drive API*, copia el `Client ID` (y `Client Secret` si aplica).
2. **Dropbox App Console**: Tipo *Scoped access*, permisos `files.content.write`, `files.content.read`, `account_info.read`. Copia la `App key` como `Client ID`.
3. **Microsoft Entra / Azure (OneDrive)**: Tipo *Public client/native*, permisos `offline_access`, `Files.ReadWrite`, `User.Read`. Copia el `Application (client) ID`.

Luego abre OBS → **Herramientas → Cloud Mirror - Configuración... → Cuentas Cloud**, pega tu Client ID y pulsa **Conectar cuenta**.
