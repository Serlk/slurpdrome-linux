# Fills translations/*.ts from the tables below. Run after lupdate added new strings:
#   lupdate -no-obsolete src qml -ts translations/slurpdrome_ru.ts
#   lupdate -no-obsolete -pluralonly src qml -ts translations/slurpdrome_en.ts   (English: plural forms only)
import xml.etree.ElementTree as ET, sys
RU = {
"Server added — fetching the library": "Сервер добавлен — загружаю библиотеку",
"Add a server": "Добавить сервер", "Address, e.g. music.example.org": "Адрес, например music.example.org",
"User name": "Имя пользователя", "Password": "Пароль", "Name (optional)": "Название (необязательно)",
"Without http:// the address is taken as https. The password itself is not stored — only a login token for this server.":
    "Без http:// адрес считается https. Сам пароль не сохраняется — только токен входа для этого сервера.",
"Connecting…": "Подключение…", "Connect": "Подключиться", "Album": "Альбом",
"Remove from favourites": "Убрать из избранного", "Add to favourites": "Добавить в избранное",
"Play": "Играть", "Shuffle": "Вперемешку",
"Enter the server address and the user name": "Введите адрес сервера и имя пользователя",
"Play everything by this artist": "Играть всё этого исполнителя", "Shuffle this artist": "Исполнитель вперемешку",
"Clear": "Очистить", "Keyboard shortcuts": "Горячие клавиши", "Close": "Закрыть",
"Play or pause": "Пуск или пауза", "Seek back / forward": "Перемотка назад / вперёд",
"Next / previous track": "Следующий / предыдущий трек", "Favourite the current track": "Текущий трек в избранное",
"Shuffle / repeat": "Вперемешку / повтор", "Search": "Поиск", "Player / queue": "Плеер / очередь",
"Home / library / playlists": "Главная / библиотека / плейлисты", "Settings": "Настройки",
"Actions for the selected item": "Действия с выбранным", "Move a track in the queue": "Передвинуть трек в очереди",
"Remove a track from the queue": "Убрать трек из очереди", "Back": "Назад", "This help": "Эта справка",
"Shuffle everything": "Всё вперемешку", "Synchronise": "Синхронизировать",
"Connect your Navidrome server": "Подключите свой сервер Navidrome", "Fetching your library…": "Загружаю библиотеку…",
"The library is empty": "Библиотека пуста",
"Your music stays on your server; Slurpdrome keeps a copy of the catalogue to browse it offline.":
    "Музыка остаётся на вашем сервере; Slurpdrome хранит копию каталога, чтобы листать его без сети.",
"Synchronise to fetch the catalogue from your server.": "Синхронизируйте, чтобы загрузить каталог с сервера.",
"Recently added": "Недавно добавленные", "Recently played": "Недавно слушали", "Most played": "Самые слушаемые",
"Favourites": "Избранное", "Something else": "Что-нибудь ещё",
"By name": "По названию", "Newest first": "Сначала новые", "By year": "По году", "By artist": "По исполнителю",
"Library": "Библиотека", "Shuffle these tracks": "Эти треки вперемешку", "Albums": "Альбомы", "Artists": "Исполнители",
"Tracks": "Треки", "Playlists": "Плейлисты", "Filter": "Фильтр", "Nothing matches “%1”": "По запросу «%1» ничего нет",
"Nothing here yet": "Здесь пока пусто", "Actions": "Действия", "Play now": "Играть сейчас", "Play next": "Играть следующим",
"Will play next": "Сыграет следующим", "Add to the queue": "Добавить в очередь", "Added to the queue": "Добавлено в очередь",
"Go to the album": "Перейти к альбому", "Go to the artist": "Перейти к исполнителю", "Move up": "Выше", "Move down": "Ниже",
"Remove from the queue": "Убрать из очереди", "Now playing: %1": "Сейчас играет: %1", "Buffering…": "Буферизация…",
"Previous": "Предыдущий", "Pause": "Пауза", "Next": "Следующий", "Home": "Главная",
"Nothing in the queue can be played: no source is available": "Из очереди нечего играть: ни один источник недоступен",
"Cannot play “%1”: %2": "Не удаётся сыграть «%1»: %2", "Queue": "Очередь", "Now playing": "Сейчас играет",
"Clear the queue": "Очистить очередь", "Show the player": "Показать плеер", "Show the queue": "Показать очередь",
"Shuffle is on": "Вперемешку: включено", "Shuffle is off": "Вперемешку: выключено", "Repeat is off": "Повтор выключен",
"Repeating the queue": "Повтор очереди", "Repeating this track": "Повтор этого трека", "The queue is empty": "Очередь пуста",
"Artists, albums, tracks": "Исполнители, альбомы, треки", "Type to search": "Начните печатать", "Artist": "Исполнитель",
"Position": "Позиция", "Servers": "Серверы", "Really remove?": "Точно удалить?", "Remove": "Удалить", "Stop": "Остановить",
"Synchronise now": "Синхронизировать сейчас", "Last synchronised %1": "Последняя синхронизация: %1",
"Not synchronised yet": "Ещё не синхронизировано", "Synchronise automatically": "Синхронизировать автоматически",
"Never": "Никогда", "Every 6 hours": "Каждые 6 часов", "Every 12 hours": "Каждые 12 часов", "Daily": "Раз в сутки",
"Every 3 days": "Раз в 3 дня", "Playback": "Воспроизведение", "Streaming quality": "Качество потока",
"Applies from the next track": "Применяется со следующего трека", "Original": "Оригинал", "ReplayGain": "ReplayGain",
"Evens out loudness; only ever turns tracks down": "Выравнивает громкость; треки только приглушаются",
"Off": "Выкл", "Track": "По треку", "Report plays to the server": "Сообщать серверу о прослушиваниях",
"Play counts and “now playing” (scrobbling)": "Счётчики и «сейчас играет» (скробблинг)", "On": "Вкл",
"Seek step": "Шаг перемотки", "Appearance": "Оформление", "Theme": "Тема", "Follow the system": "Как в системе",
"Light": "Светлая", "Dark": "Тёмная", "Accent colour": "Акцентный цвет", "Orange": "Оранжевый", "Amber": "Янтарный",
"Green": "Зелёный", "Teal": "Бирюзовый", "Blue": "Синий", "Violet": "Фиолетовый", "Pink": "Розовый",
"Merging the library": "Объединяю библиотеку",
"Any network": "Любая сеть", "Clear the cache": "Очистить кэш", "Delete all": "Удалить все", "Download": "Скачать",
"Download favourites automatically": "Скачивать избранное автоматически", "Download over": "Скачивать через",
"Download quality": "Качество загрузок", "Downloading": "Скачиваю", "Downloads": "Загрузки",
"Every track you like is kept on the device": "Каждый понравившийся трек хранится на устройстве",
"For tracks downloaded from now on": "Для треков, скачанных с этого момента",
"Hide the password": "Скрыть пароль", "Show the password": "Показать пароль", "In the cache: %1": "В кэше: %1",
"Keep offline": "Держать офлайн", "No longer kept offline": "Больше не хранится офлайн",
"Nothing downloaded yet — use “Download” or “Keep offline” in an item's actions":
    "Пока ничего не скачано — выберите «Скачать» или «Держать офлайн» в действиях элемента",
"Offline": "Офлайн", "Offline mode": "Офлайн-режим",
"Play only what is on the device; no network use": "Играть только то, что на устройстве; сеть не используется",
"Played tracks stay on the device; the oldest go first": "Сыгранные треки остаются на устройстве; старые удаляются первыми",
"Quality on Wi-Fi": "Качество по Wi-Fi", "Quality on mobile data": "Качество по мобильной сети",
"Really delete?": "Точно удалить?", "Remove the download": "Удалить загрузку", "Retry %1 failed": "Повторить сбойные: %1",
"Stop keeping offline": "Не держать офлайн", "Stream cache": "Кэш потока", "Streaming": "Стриминг",
"When the network is metered": "Когда сеть с оплатой за трафик", "Wi-Fi only": "Только Wi-Fi",
"Will be kept offline": "Будет храниться офлайн", "Will download on Wi-Fi": "Скачается по Wi-Fi",
"%1 Mix": "Микс: %1", "%1 Radio": "Радио: %1", "%1 and similar artists": "%1 и похожие исполнители",
"A genre you listen to the most": "Жанр, который вы слушаете чаще всего", "A track must match": "Трек должен подходить под",
"Add a rule": "Добавить правило", "Added": "Добавлен", "Album mix": "Микс по альбому", "Artist radio": "Радио исполнителя",
"At most": "Не больше", "Bitrate, kbps": "Битрейт, kbps", "Building a mix…": "Собираю микс…", "By album": "По альбому",
"By rating": "По рейтингу", "By title": "По названию", "Delete the playlist": "Удалить плейлист", "Discovery": "Открытия",
"Downloaded": "Скачан", "Duration, sec": "Длительность, сек", "Edit the rules": "Изменить правила", "Favourite": "В избранном",
"Favourites mixed with something new": "Любимое вперемешку с новым", "Forgotten hits": "Забытые хиты", "Format": "Формат",
"Fresh arrivals": "Свежие поступления", "Genre": "Жанр", "Give the playlist a name": "Дайте плейлисту название",
"In the last 2 days": "За последние 2 дня", "In the last day": "За последние сутки", "In the last week": "За последнюю неделю",
"Keep playing when the queue ends": "Продолжать, когда очередь закончилась", "Leave out what was played": "Не брать то, что звучало",
"Longest first": "Сначала длинные", "Lossless": "Lossless", "Loved but forgotten": "Любимое, но забытое", "Mix length": "Длина микса",
"Mixes": "Миксы", "Mixes for you": "Миксы для вас", "Most played first": "Сначала самые слушаемые", "My Mix": "Мой микс",
"My own rules": "Свои правила", "Name": "Название", "Never played": "Никогда не слушал", "New mixes": "Новые миксы",
"New music in “My Mix”": "Новое в «Моём миксе»", "New smart playlist": "Новый умный плейлист",
"No favourites yet — the heart in the player or F adds the current track": "Избранного пока нет — сердечко в плеере или клавиша F добавляет текущий трек",
"No limit": "Без ограничения", "No track matches these rules": "Под эти правила не подходит ни один трек",
"Not enough music for a mix": "Для микса не хватает музыки", "Not played in a while": "Давно не звучали", "Nothing": "Ничего",
"Order": "Порядок", "Play count": "Прослушиваний", "Played": "Слушал", "Radio is off": "Радио выключено",
"Radio is on: similar music follows": "Радио включено: дальше пойдёт похожая музыка", "Random": "Случайно",
"Random Mix": "Случайный микс", "Rating": "Рейтинг", "Recently played first": "Сначала недавно игравшие",
"Remove this rule": "Убрать правило", "Save": "Сохранить",
"Similar music follows albums and searches; your own playlists stop": "После альбомов и поиска идёт похожая музыка; свои плейлисты останавливаются",
"Smart playlist": "Умный плейлист", "Song mix": "Микс по треку", "Start from": "Начать с",
"Stuff you haven't heard yet": "Вы это ещё не слушали", "The 2000s": "Нулевые",
"The share of tracks you have not played yet": "Доля треков, которые вы ещё не слушали", "Title": "Название",
"Top rated": "Высокий рейтинг", "Year": "Год", "Your whole library, shuffled": "Вся библиотека вперемешку",
"any rule": "любое правило", "between": "от..до", "contains": "содержит", "days": "дней", "does not contain": "не содержит",
"every rule": "все правила", "Music on this device": "Музыка на устройстве",
"Files in your Music folder join the library": "Файлы из папки «Музыка» добавляются в библиотеку",
"Folders…": "Папки…", "Folders with music": "Папки с музыкой", "Paths, separated by ;": "Пути через ;",
"Scanning the device": "Сканирую устройство", "This device": "Это устройство", "Red": "Красный", "Indigo": "Индиго",
"Lime": "Лайм", "Graphite": "Графит", "Pure black background": "Чёрный фон",
"For OLED screens, in the dark theme": "Для OLED-экранов, в тёмной теме", "Frosted glass bars": "Матовое стекло панелей",
"Blur what scrolls under the bottom bars; costs some GPU": "Размывать то, что прокручивается под нижними панелями; нагружает GPU",
"Reduce motion": "Меньше анимации", "Animations snap instead of moving": "Анимации переключаются мгновенно", "Add to a playlist": "Добавить в плейлист", "Cancel": "Отмена", "Genre radio": "Радио жанра",
"Genres": "Жанры", "Looking for the lyrics…": "Ищу текст…", "New playlist": "Новый плейлист", "New playlist…": "Новый плейлист…",
"No lyrics for this track": "Для этого трека текста нет", "OK": "ОК", "Open the genre": "Открыть жанр",
"Playlist not saved: %1": "Плейлист не сохранён: %1", "Playlist saved": "Плейлист сохранён", "Popular": "Популярное",
"Remove from this playlist": "Убрать из этого плейлиста", "Rename": "Переименовать", "Rename the playlist": "Переименовать плейлист",
"Save the queue": "Сохранить очередь", "Save the queue as a playlist": "Сохранить очередь как плейлист",
"Show the cover": "Показать обложку", "Show the lyrics": "Показать текст", "Similar artists": "Похожие исполнители",
"Sleep timer": "Таймер сна", "Stops in %1": "Остановится через %1", "Stops when this track ends": "Остановится в конце трека",
"This playlist's server is not set up any more": "Сервер этого плейлиста больше не подключён",
"Turn the timer off": "Выключить таймер", "When this track ends": "Когда закончится трек", "end of track": "конец трека", "End of the queue": "Конец очереди", "Mix": "Микс", "Playing a mix": "Играет микс",
"Playing a playlist": "Играет плейлист", "Radio": "Радио", "Up next: %1": "Далее: %1", "greater than": "больше", "in the last N days": "за последние N дней", "is": "равно",
"is not": "не равно", "less than": "меньше", "never": "никогда", "no": "нет", "not in the last N days": "не за последние N дней",
"starts with": "начинается с", "value": "значение", "yes": "да",
"%1 (mine)": "%1 (мой)", "%1 Hz": "%1 Гц", "%1 kHz": "%1 кГц", "AutoEq: %1": "AutoEq: %1",
"Bass boost": "Больше баса", "Treble boost": "Больше верхов", "Vocal": "Вокал", "Loudness": "Тонкомпенсация",
"Rock": "Рок", "Electronic": "Электроника", "Speech": "Речь", "Flat": "Ровный",
"Bind": "Привязать", "Bound": "Привязан", "Close the catalogue": "Закрыть каталог", "Crossfade": "Кроссфейд",
"Delete": "Удалить", "Downloading…": "Загружаю…", "Equaliser": "Эквалайзер", "Equaliser: %1": "Эквалайзер: %1",
"Find my headphones": "Найти мои наушники", "Flatten": "Обнулить", "Headphone model": "Модель наушников",
"Keep the device awake while playing": "Не засыпать во время воспроизведения",
"Music does not stop when the device would go to sleep": "Музыка не прервётся, когда устройство собралось бы уснуть",
"Loading the catalogue…": "Загружаю каталог…", "No profile of its own": "Своего профиля нет",
"Nothing found": "Ничего не найдено", "Pause when headphones disconnect": "Пауза при отключении наушников",
"Playback speed": "Скорость воспроизведения", "Playback speed: ×%1": "Скорость: ×%1",
"Playing music": "Играет музыка", "Preamp": "Предусиление", "Profile saved": "Профиль сохранён", "Profiles": "Профили",
"Profiles, headphone corrections (AutoEq), per output device": "Профили, коррекция наушников (AutoEq), свой для каждого устройства",
"The catalogue is empty": "Каталог пуст", "The pitch stays the same": "Высота тона не меняется",
"The profile was not recognised": "Профиль не распознан",
"This profile is switched on with the device": "Этот профиль включается вместе с устройством",
"Tracks blend into each other; albums stay gapless": "Треки перетекают друг в друга; альбомы идут без пауз",
"Undo": "Отменить", "this device": "этого устройства", "“%1” is now used for %2": "«%1» теперь используется для %2",
"A note (optional)": "Заметка (необязательно)", "Albums of long tracks are books": "Альбомы из длинных треков — книги",
"Audiobooks": "Аудиокниги", "Bookmark here (%1)": "Закладка здесь (%1)", "Bookmarks": "Закладки", "Change": "Изменить",
"Chapter %1 of %2": "Глава %1 из %2", "Continue listening": "Продолжить слушать", "Continue: %1": "Продолжить: %1",
"Finished — listen again": "Дослушано — слушать заново", "Genres that are books": "Жанры, которые считаются книгами",
"Going on in a book after five minutes or more": "При возвращении к книге через пять минут и больше",
"Looking for album images": "Ищу образы альбомов", "New bookmark": "Новая закладка",
"Remove a bookmark": "Удалить закладку", "Remove a bookmark…": "Удалить закладку…",
"Rewind after a long pause": "Отмотать назад после долгой паузы", "Separated by commas": "Через запятую",
"Speed of audiobooks": "Скорость аудиокниг",
"Three or more tracks of twenty minutes on average": "Три и больше треков в среднем по двадцать минут",
"Track %1": "Трек %1",
"Added to “%1”": "Добавлено в «%1»", "Copy to %1": "Скопировать на %1", "Copy to this device": "Скопировать на устройство",
"Empty so far — “Add to a playlist” in a track's actions puts it here":
    "Пока пусто — «Добавить в плейлист» в действиях трека положит его сюда",
"New playlist on the server…": "Новый плейлист на сервере…", "New playlist on this device…": "Новый плейлист на устройстве…",
"On this device": "На устройстве", "Sending the playlist…": "Отправляю плейлист…",
"Sent: %1 tracks; %2 are not on that server": "Отправлено треков: %1; на этом сервере нет: %2",
"Looking for devices on the network…": "Ищу устройства в сети…", "Louder (%1)": "Громче (%1)", "Quieter": "Тише",
"Play on": "Где играть", "Play on another device": "Играть на другом устройстве", "Playing on %1": "Играет на %1",
"Playing on this device": "Играет на этом устройстве", "Search again": "Искать снова",
}
RU_CTX = {("SettingsPage", "Album"): "По альбому"}
RU_N = {"%n track(s)": ["%n трек", "%n трека", "%n треков"], "%n album(s)": ["%n альбом", "%n альбома", "%n альбомов"],
        "%n artist(s)": ["%n исполнитель", "%n исполнителя", "%n исполнителей"],
        "%n playlist(s)": ["%n плейлист", "%n плейлиста", "%n плейлистов"],
        "%n second(s)": ["%n секунда", "%n секунды", "%n секунд"],
        "%n downloading": ["%n скачивается", "%n скачиваются", "%n скачиваются"],
        "%n in the queue": ["%n в очереди", "%n в очереди", "%n в очереди"],
        "%n track(s) downloaded": ["%n трек скачан", "%n трека скачано", "%n треков скачано"],
        "%n track(s) waiting for Wi-Fi": ["%n трек ждёт Wi-Fi", "%n трека ждут Wi-Fi", "%n треков ждут Wi-Fi"],
        "%n genre(s)": ["%n жанр", "%n жанра", "%n жанров"],
        "%n star(s)": ["%n звезда", "%n звезды", "%n звёзд"],
        "%n profile(s) from AutoEq": ["%n профиль из AutoEq", "%n профиля из AutoEq", "%n профилей из AutoEq"],
        "A measured correction with %n filter(s); it rarely needs touching":
            ["Измеренная коррекция из %n фильтра; править её обычно незачем",
             "Измеренная коррекция из %n фильтров; править её обычно незачем",
             "Измеренная коррекция из %n фильтров; править её обычно незачем"],
        "Sent: %n track(s)": ["Отправлен %n трек", "Отправлено %n трека", "Отправлено %n треков"],
        "%n device(s) found": ["Найдено %n устройство", "Найдено %n устройства", "Найдено %n устройств"],
        "In %n minute(s)": ["Через %n минуту", "Через %n минуты", "Через %n минут"],
        "%n track(s) match": ["%n трек подходит", "%n трека подходят", "%n треков подходят"],
        "%n waiting for Wi-Fi": ["%n ждёт Wi-Fi", "%n ждут Wi-Fi", "%n ждут Wi-Fi"]}
EN_N = {k: [k.replace("(s)", ""), k.replace("(s)", "s")] for k in RU_N}

def fill(path, plain, ctxmap, plural):
    tree = ET.parse(path)
    missing = []
    for c in tree.getroot().findall("context"):
        ctx = c.find("name").text
        for m in c.findall("message"):
            src = m.find("source").text
            tr = m.find("translation")
            if m.get("numerus"):
                forms = plural.get(src)
                if not forms: missing.append(src); continue
                for old in tr.findall("numerusform"): tr.remove(old)
                for f in forms: ET.SubElement(tr, "numerusform").text = f
            else:
                text = ctxmap.get((ctx, src), plain.get(src) if plain is not None else None)
                if text is None: missing.append(src); continue
                tr.text = text
            tr.attrib.pop("type", None)
    tree.write(path, encoding="utf-8", xml_declaration=True)
    with open(path, encoding="utf-8") as f: body = f.read()
    with open(path, "w", encoding="utf-8") as f: f.write(body.replace("?>\n", "?>\n<!DOCTYPE TS>\n", 1) + "\n")
    return missing

m = fill("translations/slurpdrome_ru.ts", RU, RU_CTX, RU_N) + fill("translations/slurpdrome_en.ts", None, {}, EN_N)
if m: print("untranslated:", *sorted(set(m)), sep="\n  "); sys.exit(1)
print("translations complete")
