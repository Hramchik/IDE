# IDE

🇷🇺 [Русский](#русский) · 🇬🇧 [English](#english)

---

## Русский

Лёгкая IDE для Windows на C++20 и Qt 6. Цель — быстрый редактор с низким потреблением памяти.

> Проект на ранней стадии (0.x): API плагинов и форматы файлов ещё будут меняться.

### Возможности
- Дерево проекта с созданием, переименованием и удалением файлов
- Вкладки, сохранение, «Сохранить как»
- Подсветка синтаксиса на [tree-sitter](https://tree-sitter.github.io/) с инкрементальным парсингом
- Языки подключаются пакетами из папки `languages/`
- Поиск и замена
- Импорт тем VS Code
- Плагины на Lua

### Установка
Скачай установщик со страницы [Releases](https://github.com/Hramchik/IDE/releases).

### Сборка из исходников
Нужно:
- Qt 6.8+ (llvm-mingw_64) с модулями Widgets, Quick, QuickWidgets
- CMake 3.26+ и Ninja
- Inno Setup 6, только если нужен установщик (необязательно)

tree-sitter, грамматики C/C++ и Lua скачиваются автоматически через FetchContent.

```
cmake -S . -B build -G Ninja ^
  -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/llvm-mingw_64 ^
  -DCMAKE_C_COMPILER=/path/to/llvm-mingw/bin/clang.exe ^
  -DCMAKE_CXX_COMPILER=/path/to/llvm-mingw/bin/clang++.exe
cmake --build build
```

C и C++ компилятор должны быть одним и тем же clang из Qt, иначе tree-sitter слинкуется с конфликтующим рантаймом GCC.

### Ветки
- `main` — стабильные релизы
- `dev` — текущая разработка, PR присылайте сюда
- `exp/*` — эксперименты

### Лицензия
[MPL-2.0](LICENSE)

---

## English

A lightweight IDE for Windows built with C++20 and Qt 6. The goal is a fast, low-memory editor.

> Early stage (0.x): the plugin API and file formats may still change.

### Features
- Project tree: create, rename and delete files
- Tabs, Save, Save As
- Syntax highlighting powered by [tree-sitter](https://tree-sitter.github.io/) with incremental parsing
- Languages are added as packages in `languages/`
- Find and replace
- VS Code theme import
- Lua plugins

### Installation
Download the installer from [Releases](https://github.com/Hramchik/IDE/releases).

### Building from source
Requirements:
- Qt 6.8+ (llvm-mingw_64) with Widgets, Quick, QuickWidgets
- CMake 3.26+ and Ninja
- Inno Setup 6, only for building the installer (optional)

tree-sitter, the C/C++ grammars and Lua are fetched automatically via FetchContent.

```
cmake -S . -B build -G Ninja ^
  -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/llvm-mingw_64 ^
  -DCMAKE_C_COMPILER=/path/to/llvm-mingw/bin/clang.exe ^
  -DCMAKE_CXX_COMPILER=/path/to/llvm-mingw/bin/clang++.exe
cmake --build build
```

Both the C and C++ compilers must be the same clang shipped with Qt, otherwise tree-sitter links against a conflicting GCC runtime.

### Branches
- `main` — stable releases
- `dev` — active development, send PRs here
- `exp/*` — experiments

### License
[MPL-2.0](LICENSE)