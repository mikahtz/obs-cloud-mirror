<p align="center">
  <img src="docs/assets/logo.png" alt="OBS Cloud Mirror" width="128">
</p>

<h1 align="center">OBS Cloud Mirror</h1>

<p align="center">
  Respalda tus directos de <strong>OBS Studio 33</strong> (Horizontal, Aitum Vertical o Ambas) directamente en <strong>Google Drive</strong> o <strong>Dropbox</strong> sin usar un tercer encoder de video.
</p>

<p align="center">
  <a href="https://github.com/mikahtz/obs-cloud-mirror/releases/latest"><strong>Descargar v0.1.1 (Windows x64)</strong></a> ·
  <a href="https://mikahtz.github.io/obs-cloud-mirror/">Página oficial</a> ·
  <a href="https://mikahtz.github.io/obs-cloud-mirror/privacy.html">Privacidad</a> ·
  <a href="https://mikahtz.github.io/obs-cloud-mirror/terms.html">Términos</a>
</p>

---

## Instalación (1 clic)

1. Descarga **`obs-cloud-mirror-setup-v0.1.1.exe`** desde la sección de [Releases](https://github.com/mikahtz/obs-cloud-mirror/releases/latest).
2. Cierra **OBS Studio** si está abierto y ejecuta el instalador.
3. Abre OBS Studio y ve a **Herramientas → Cloud Mirror - Configuración...**.

*(También disponible versión portable `obs-cloud-mirror-v0.1.1-windows-x64.zip` en Releases).*

## Cómo usarlo

1. En la pestaña **Cuentas Cloud**, pulsa **Iniciar sesión** en **Google Drive** o **Dropbox**. Se abrirá tu navegador para autorizar la cuenta automáticamente.
2. En la pestaña **Señal y Audio**, elige:
   - **Señal**: Horizontal (programa principal), Vertical (Aitum Vertical) o Ambas.
   - **Pistas de audio**: marca las pistas que quieras (`1` a `6`) como en el mezclador nativo de OBS.
   - **Destino**: carpeta remota en Dropbox, o carpeta / URL de Google Drive.
   - **Formato**: `.mp4` (Fragmented MP4) o `.mkv` (Matroska).
3. Pulsa **Guardar**. Al iniciar directo, el respaldo se enviará automáticamente en vivo a la nube **sin re-codificar el video**.

*(Opcional: activa **Paneles → Cloud Mirror** para ver el estado, MB subidos y velocidad en vivo).*

> [!WARNING]
> **Si vas a transmitir en Kick:** debes seleccionar la **misma pista de audio que usa tu stream principal** (por defecto, la **pista 1**). A diferencia de Twitch (que sí crea una pista VOD separada, normalmente la pista 2), Kick no tiene pista VOD independiente. Si eliges una pista que no está siendo codificada por tu directo principal, el plugin creará un encoder de audio adicional y OBS Studio puede crashear al iniciar la transmisión (`obs.dll!calculate_batch_size`, error `c0000094`).

## Características

- **Zero Re-encode**: comparte el mismo `obs_encoder_t*` del directo activo (ideal para PCs de bajos recursos).
- **Horizontal, Aitum Vertical o Ambas**: detección automática del canvas vertical.
- **Multi-pista de audio (1–6)**: checkboxes al estilo nativo de OBS, reutilizando encoders activos siempre que sea posible.
- **Muxing en memoria RAM**: no llena tu SSD local ni frena tu transmisión si falla el internet temporalmente.
- **Seguridad**: OAuth 2.0 + PKCE, proxy serverless para Google Drive (sin `client_secret` en el `.dll`) y tokens cifrados localmente con **Windows DPAPI**.

## Requisitos

- Windows 10 / 11 (64-bit)
- OBS Studio **33.x** (x64)

---

<details>
<summary><strong>Para desarrolladores (compilar desde código fuente)</strong></summary>

### Pruebas unitarias del núcleo (sin SDK de OBS)

```powershell
cmake --preset unit-tests
cmake --build --preset unit-tests
ctest --test-dir build_tests --output-on-failure
```

### Compilar el plugin `.dll` en Windows

Requiere Visual Studio 2022 Build Tools (MSVC), CMake ≥ 3.28, Qt6, FFmpeg y headers de `libobs`/`obs-frontend-api`.

```powershell
.\scripts\build-windows.ps1 -UseLocalObsDeps -InstallToProgramData
```

Los Client IDs opcionales y la URL del proxy OAuth (ver `deploy/cloudflare-worker/`) se inyectan en tiempo de compilación mediante `-DCLOUD_MIRROR_GDRIVE_CLIENT_ID`, `-DCLOUD_MIRROR_DROPBOX_CLIENT_ID` y `-DCLOUD_MIRROR_OAUTH_PROXY_URL`.

</details>

---

## Licencia y transparencia

- **Licencia**: [GPL-2.0](LICENSE) (compatible con `libobs` de OBS Studio).
- **Transparencia**: Desarrollado con asistencia de IA (Google Antigravity) y probado localmente en OBS Studio 33.0.3.
