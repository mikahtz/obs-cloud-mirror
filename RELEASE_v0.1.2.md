# OBS Cloud Mirror v0.1.2

Corrección definitiva del crash `c0000094` al crear pistas de audio propias y nueva opción de pistas independientes aisladas por VOD.

## Novedades

- **Pistas de audio independientes por VOD (Horizontal y Vertical):**
  - Nuevas opciones por lienzo: *"Crear pista independiente SOLO para el VOD horizontal si la transmisión usa otra"* y *"Crear pista independiente SOLO para el VOD vertical si la transmisión usa otra"* (activadas por defecto).
  - Si tu stream horizontal usa la pista 1 y eliges la 2 en Cloud Mirror, se crea un encoder AAC aislado (`obs_cloud_mirror_h_audio_t2`) **únicamente** para el VOD horizontal sin tocar la transmisión.
  - Si Aitum Vertical usa la pista 3 y eliges la 4 en Cloud Mirror, se crea un encoder AAC aislado (`obs_cloud_mirror_v_audio_t4`) **únicamente** para el VOD vertical sin tocar la transmisión.
  - Si la pista elegida ya está activa en otra salida de OBS (p. ej. pista VOD de Twitch), la reutiliza automáticamente con 0% de CPU extra.
- **Fix definitivo del crash `0xC0000094` (`obs.dll!calculate_batch_size`):**
  - `interceptor_start()` ahora llama `obs_output_initialize_encoders()` antes de abrir el muxer y comenzar la captura de paquetes, y valida que `sample_rate > 0` y `frame_size > 0` en cada encoder de audio.
- **Documentación:** actualizado el aviso en `README.md` reflejando el soporte seguro de pistas independientes en Kick.

## Instalación

1. Cierra **OBS Studio** si está abierto.
2. Ejecuta `obs-cloud-mirror-setup-v0.1.2.exe` (o reemplaza los archivos usando `obs-cloud-mirror-v0.1.2-windows-x64.zip`).
3. Abre OBS Studio y ve a **Herramientas → Cloud Mirror - Configuración...**.
