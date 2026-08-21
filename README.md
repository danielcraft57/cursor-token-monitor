# Cursor Token Monitor (C++ / Win32)

Vrai widget natif Windows 10. Pas de navigateur, pas d'Electron.

## Ce que ca fait

- Fenetre compacte, toujours au premier plan, en haut a droite
- Onglets Top / Cursor / Autres avec classement des modeles
- Double-clic : agrandit le detail
- Clic droit : rafraichit
- Croix et tray : quitter / masquer
- Alerte a 80% d'usage
- Token lu localement (`state.vscdb` / `storage.json`)
- APIs Cursor : `GetCurrentPeriodUsage` + `GetAggregatedUsageEvents`

## Build

```bat
set PATH=C:\Users\loicDaniel\Tools\llvm-mingw\llvm-mingw-20260616-ucrt-x86_64\bin;C:\Program Files\CMake\bin;%PATH%
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build -j
ctest --test-dir build --output-on-failure
```

Executable : `build\cursor-token-monitor.exe`

## Icones

Tout est dans `assets/` :

- `assets/icon.svg`
- `assets/icon.png`
- `assets/icon.ico` (icone Windows, embarquee dans l'exe)

Regenerer PNG/ICO :

```powershell
powershell -ExecutionPolicy Bypass -File scripts\generate_icons.ps1
```

## Raccourcis Windows

```powershell
powershell -ExecutionPolicy Bypass -File scripts\install_shortcuts.ps1
```

Cree un `.lnk` classique :

- Bureau
- Menu Demarrer
