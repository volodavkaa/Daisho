# Daisho — Paired Katana Framework

**SKSE plugin source · Skyrim Special Edition · 0.8.1 preview**

Daisho поєднує одноручну й дворучну катани з інших модів. Коли гравець екіпірує будь-яку з них у праву руку, а друга є в інвентарі, обидві відображаються на лівому стегні. У піхвах клавіша **G** змінює вибір. Коли зброя в руках, одне натискання запускає повернення поточної катани й діставання другої.

Тут зберігаються вихідні файли `Daisho.dll`, сценарії збирання, тести й приклади JSON. Для гри потрібний пакет Daisho Core з `Daisho.esp` та анімаціями, сумісні SKSE64, Address Library, Open Animation Replacer, XPMSSE й оригінальні моди зброї.

## Як додати пару

Створи файл `SKSE/Plugins/Daisho/Pairs/MyPair.json` у UTF-8. Заміни назви плагінів і локальні FormID на записи WEAP свого мода. Наприклад, для Bamboo Kitsune підходить такий [файл](patches/Kitsune/SKSE/Plugins/Daisho/Pairs/BambooKitsune.json).

```json
{
  "1H": "BambooKitsune.esp|0x800",
  "2H": "BambooKitsune.esp|0x802"
}
```

Один файл описує одну пару. Бери локальні ID без префікса порядку завантаження. Типи зброї мають бути OneHandSword і TwoHandSword. Для стандартного відображення потрібна статична геометрія BSTriShape та окрема форма чи група Scb. Після зміни конфігурації перезапусти гру.

## Збірка DLL на Windows x64

1. Встанови Visual Studio 2022 з інструментами C++ та Windows SDK із C++/WinRT. Якщо встановлена інша редакція Visual Studio, задай `VSROOT`.
2. Задай `WJ_SDK` як кореневий каталог залежностей. Помісти [CommonLibSSE-NG з підтримкою 1.7 та Address Library V5](https://github.com/Zzyxz/CommonLibSSE-NG/tree/d4ee41104c391ac4e19093c97c3a76138bf6b55a/extern/CommonLibSSE) у `%WJ_SDK%\vendor\CommonLibSSE`. У ньому мають бути `include` та `src`.
3. Для spdlog 1.15.3 задай `SPDLOG_ROOT` так, щоб заголовки лежали в `%SPDLOG_ROOT%\include`. Потрібна статична збірка x64 Release з `/MT` та вбудованим fmt. Файл бібліотеки має лежати за шляхом `%WJ_SDK%\build\spdlog\Release\spdlog.lib`.
4. У корені репозиторію виконай наведені команди.

```bat
tools\compile.cmd test
tools\compile_daisho.cmd sdk
tools\compile_daisho.cmd core
tools\compile_daisho.cmd runtimes
```

Результат — `build\Daisho\NG\Daisho.dll`. [Список версій](src/Versions.h) охоплює 1.5.97, 1.6.640, 1.6.659, 1.6.1130, 1.6.1170, 1.6.1179, 1.7.99 і 1.7.104. Перевірки поза грою охоплюють реєстрацію пар, перемикання, видимість моделей і вибір гілки CommonLib. Перевірка 0.8.1 у Skyrim ще попереду.

[Умови використання сторонніх бібліотек](THIRD_PARTY_NOTICES.txt) стосуються відповідних залежностей.
