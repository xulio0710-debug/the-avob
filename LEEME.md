# ABOV v0.1 (by gebe)

## Obtener el VST3 para Windows con GitHub
1. Crea un repositorio nuevo y sube TODO el contenido de esta carpeta, incluida `.github`
   (si no se sube: Add file > Create new file > `.github/workflows/build.yml` y pega su contenido).
2. Pestaña Actions > "ABOV VST3 Windows". Espera a que termine en verde.
3. Descarga el artefacto `ABOV-VST3-Windows` y copia la carpeta `ABOV.vst3`
   en `C:\Program Files\Common Files\VST3`.

## O en tu PC (Visual Studio 2022 con C++, CMake y Git)
    cmake -B build
    cmake --build build --config Release

## Pendiente
Presets, igualación de sonoridad en COMPARE (ahora solo alterna A/B), diseño fiel a la imagen,
sprites transparentes en alta resolución, sobremuestreo del detector del limitador (true peak).
