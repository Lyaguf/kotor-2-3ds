"""Append local text resources to scene.bin or convert a matching PC TLK for SD."""
import argparse
import json
import os
from pathlib import Path
import re
from struct import pack, unpack_from
from typography import clean
from zlib import crc32
import prompts


# English is the stored scene key, even when a different language is selected.
# Retain the original StringRef at the point where PC resources are resolved.
_references = {}


def track(ref, text):
    if ref != 0xffffffff and text:
        _references[ref] = text
    return text


RUSSIAN = {
    'Menu': 'Меню',
    'Party': 'Группа', 'Party selection': 'Выбор группы', 'Add companion': 'Добавить спутника',
    'Remove a companion to open a party slot.': 'Уберите спутника, чтобы освободить место в группе.',
    'Choose up to two companions to join your leader.': 'Выберите до двух спутников для лидера.',
    'Leader': 'Лидер', 'Add': 'Добавить', 'Remove': 'Убрать', 'Atton': 'Эттон', 'Atton Rand': 'Эттон Рэнд',
    'Kreia': 'Крея', 'Objective': 'Задача', 'Choose an entry point': 'Выберите точку входа',
    'A: Entrance': 'A: Вход', 'X: Near enemies': 'X: Рядом с врагами', 'No active enemies': 'Нет активных врагов',
    'Circle Pad: Move    C Stick: Look    L: Pause': 'Circle Pad: Движение    C Stick: Обзор    L: Пауза',
    'Fallen': 'Без сознания', 'Travel': 'Перемещение', 'Tap ally and target': 'Выберите союзника и цель',
    'SELECT: Disengage': 'SELECT: Прекратить бой', 'Disengaged': 'Вне боя', 'Force Heal': 'Лечение Силой',
    'FP': 'ОС', 'Leave': 'Уйти', 'Implant': 'Имплантат', 'Head': 'Голова', 'Hands': 'Кисти',
    'Left arm': 'Левая рука', 'Right arm': 'Правая рука', 'Armor': 'Броня', 'Belt': 'Пояс',
    'Weapon': 'Оружие', 'Interface': 'Интерфейс', 'Sensors': 'Сенсоры', 'Plating': 'Обшивка',
    'Shield': 'Щит', 'Equipped': 'Надето', 'Empty': 'Пусто', 'Unarmed': 'Без оружия', 'Built-in': 'Встроено',
    'Compare': 'Сравнить', 'Reserve': 'Резерв', 'A: Select': 'A: Выбрать', 'A: Equip': 'A: Надеть',
    'A: Remove': 'A: Снять', 'X: Swap': 'X: Смена', 'L / R: Party': 'L / R: Группа',
    'Vibroblade': 'Виброклинок', 'Mining Laser': 'Шахтёрский лазер', "Atton's Ribbed Jacket": 'Куртка Эттона',
    'Padawan Robe': 'Мантия падавана', 'Combat Suit': 'Боевой костюм',
    'Droid Impact Armor Mark I': 'Ударная броня дроида I', 'Droid Impact Armor Mark II': 'Ударная броня дроида II',
    'Droid Shock Arm': 'Шокер дроида', 'Droid Repulsor': 'Репульсор дроида', 'Droid Deflector Mark I': 'Дефлектор дроида I',
    'Droid Motion Tracker': 'Датчик движения', 'Droid Fighting Upgrade': 'Боевой модуль дроида',
    'Droid Parabolic Guides': 'Параболические направляющие', 'Droid Durability Upgrade': 'Усилитель прочности',
    'Targeting Visor': 'Прицельный визор', 'Arkanian Blinders': 'Арканианские очки',
    'Czerka Defensive Gauntlets': 'Защитные перчатки «Цзерки»', 'Eriadu Strength Amplifier': 'Усилитель силы с Эриаду',
    "The Exile's Armband": 'Нарукавник Изгнанника', 'Energy Shield': 'Энергетический щит',
    'Vao Armband': 'Нарукавник Вао', 'Inertial Inhibitor': 'Инерционный ингибитор',
    'CNS Strength Enhancer': 'Усилитель силы ЦНС', 'Cardio Package': 'Кардиоимплантат', 'Response Package': 'Имплантат реакции',
    'Main Menu': 'Главное меню', 'Load Game': 'Загрузить игру', 'New Game': 'Новая игра',
    'Choose your character': 'Выберите персонажа', 'Quit the game?': 'Выйти из игры?',
    'Alternate opening. Play as a male Jedi Sentinel aboard the Ebon Hawk.': 'Другое начало. Вы играете за джедая-стража на борту «Эбенового ястреба».',
    'Original prologue. Rescue the Exile aboard the Ebon Hawk.': 'Оригинальный пролог. Спасите Изгнанника на борту «Эбенового ястреба».',
    'Distress signal': 'Сигнал бедствия',
    'An escape pod is running out of air. The last power cell can restart its life support or charge your weapon.': 'В спасательной капсуле кончается воздух. Последняя батарея может запитать систему жизнеобеспечения или зарядить ваше оружие.',
    'Send power to the pod': 'Передать энергию капсуле',
    'Leave them. Charge my weapon.': 'Бросить их. Зарядить оружие.',
    'Life support is back online. The survivors send you their shield codes. Defense +2.': 'Жизнеобеспечение восстановлено. Выжившие передают коды щита. Защита +2.',
    'The signal fades. Your weapon hums with stolen power. Attack +2.': 'Сигнал гаснет. Ваше оружие гудит от украденной энергии. Атака +2.',
    'Light Side +20   |   +500 XP': 'Свет +20   |   +500 опыта', 'Dark Side +20   |   +500 XP': 'Тьма +20   |   +500 опыта',
    'Loading area...': 'Загрузка локации...', 'Heal': 'Лечить', 'L: Pause': 'L: Пауза', 'Select an action': 'Выберите действие',
    'Stunned': 'Оглушён', 'Rapid': 'Серия', 'Flurry': 'Шквал', 'Sniper': 'Снайпер',
    'Abilities': 'Умения', 'Actions': 'Действия', 'Passive': 'Пассивно', 'Immune': 'Иммунитет',
    'Power Blast': 'Мощный выстрел', 'Power Attack': 'Мощная атака', 'Rapid Shot': 'Беглый огонь',
    'Critical Strike': 'Критический удар', 'Sniper Shot': 'Снайперский выстрел',
    'Burst of Speed': 'Ускорение', 'Energy Resistance': 'Защита от энергии',
    'Force Camouflage': 'Маскировка Силы', 'Fear': 'Страх', 'Force Push': 'Толчок Силы',
    'Off': 'Выкл.', 'On': 'Вкл.',
    'Cannot load the combat scene. Check the game data.': 'Не удалось загрузить бой. Проверьте игровые данные.',
    'Passenger stabilized': 'Пассажир вне опасности', 'Treat the passenger': 'Помогите пассажиру',
    'Damaged save': 'Повреждённое сохранение', 'Cannot read SD card': 'Не удалось прочитать SD-карту',
    'Legacy save': 'Старое сохранение', 'Cannot load this slot.': 'Не удалось загрузить сохранение из этой ячейки.',
    'Overwrite this save with your current progress?': 'Записать текущую игру поверх этого сохранения?',
    'Load this save? Unsaved progress will be lost.': 'Загрузить эту игру? Несохранённый прогресс будет потерян.',
    'Wounded Passenger': 'Раненый пассажир',
    "The passenger is stable. He'll need further treatment on Peragus.": 'Пассажир вне опасности. Ему понадобится помощь врачей на Перагусе.',
    'The passenger is in critical condition. He needs a Medpac.': 'Пассажир в критическом состоянии. Ему нужна аптечка.',
    'I found a Medpac. I can use it to treat the wounded passenger in the medical room.': 'Я нашёл аптечку. Теперь я могу помочь раненому пассажиру в медотсеке.',
    'The passenger is in critical condition. I should check the medical storage bin for a Medpac.': 'Пассажир в критическом состоянии. Нужно поискать аптечку в медицинском контейнере.',
    "There's a wounded passenger in the medical room. I need to reach him and find medical supplies.": 'В медотсеке раненый пассажир. Нужно добраться до него и найти медикаменты.',
    'The Exile': 'Изгнанник', 'Jedi Sentinel': 'Джедай-страж', 'Clothing': 'Одежда', 'Blaster Pistol': 'Бластерный пистолет',
    'Weapon Proficiency: Lightsaber': 'Владение световым мечом', 'Weapon Proficiency: Melee Weapons': 'Владение холодным оружием',
    'Jedi Defense': 'Защита джедая', 'Force Immunity: Fear': 'Иммунитет Силы: страх', 'Jedi Sense': 'Чутьё джедая',
    'These are simple garments that protect little more than the modesty of the wearer.': 'Эта простая одежда почти не защищает владельца, разве что от нескромных взглядов.',
    'Not Upgradeable\n\nThe most common ranged weapon in the galaxy is the basic blaster pistol, firing a bolt of intense coherent light powered by a replaceable power pack.': 'Не улучшается\n\nОбычный бластерный пистолет - самое распространённое стрелковое оружие в галактике. Стреляет импульсами когерентного света. Питание от сменного блока.',
    'Alignment': 'Мировоззрение', 'Dark': 'Тьма', 'Light': 'Свет', 'XP': 'Опыт', 'Points': 'Очки', 'A: Raise skill': 'A: Повысить навык',
    'Y: Level Up': 'Y: Новый уровень', 'Max level': 'Макс. уровень',
    'Save': 'Сохранить', 'Load': 'Загрузить', 'Language': 'Язык', 'Text language': 'Язык текста',
    'Quit': 'Выйти', 'Back': 'Назад', 'Character': 'Персонаж', 'Inventory': 'Инвентарь',
    'Journal': 'Журнал', 'Atlas': 'Атлас', 'Fight': 'В бой',
    'Quit the game? Unsaved progress will be lost.': 'Выйти из игры? Несохранённый прогресс будет потерян.',
    'Cancel': 'Отмена',
    'Resume': 'Продолжить', 'Voice: SD card': 'Озвучка: SD', 'Voice: English': 'Озвучка: англ.',
    'Audio unavailable': 'Звук недоступен',
    'Original text and interface': 'Исходный текст и интерфейс', 'SD text / English interface': 'Текст с SD / интерфейс на английском',
    'SD text / Russian interface': 'Текст с SD / интерфейс на русском', 'Interface and prologue only': 'Только интерфейс и пролог',
    'Cannot read text pack.': 'Не удалось прочитать языковой пакет.',
    'Changed for this session only.': 'Язык изменён только до выхода.',
    'Base': 'Игра', 'Patched': 'Изменено', 'Added': 'Добавлено', '< Zone': '< Мир', 'Zone >': 'Мир >',
    '< Area': '< Зона', 'Area >': 'Зона >',
    'Ebon Hawk': 'Эбеновый ястреб', 'Loading prologue...': 'Загрузка пролога...', 'Medical Room': 'Медотсек',
    'Completed': 'Выполнено', 'Save your current progress to the SD card?': 'Сохранить игру на SD-карту?',
    'Load the last save? Unsaved progress will be lost.': 'Загрузить последнюю игру? Несохранённый прогресс будет потерян.',
    'Game saved.': 'Игра сохранена.', 'Save failed. Check free space and SD card access.': 'Ошибка сохранения. Проверьте доступ к SD-карте и свободное место.',
    'No usable save found for this installation.': 'Нет подходящего сохранения для этой версии игры.',
    'Exile stabilized': 'Изгнанник вне опасности', 'Stabilize the Exile': 'Помогите Изгнаннику',
    'Unlock the way to Medical': 'Откройте путь в медотсек', 'Find a Medpac': 'Найдите аптечку',
    'Enter the Main Hold': 'Войдите в главный трюм', 'Open the door at the console': 'Откройте дверь с пульта',
    'Slice the Communications Console': 'Взломайте пульт связи', 'Find the Plasteel Cylinder': 'Найдите пласталевый цилиндр',
    'Medpac': 'Аптечка', 'Spike': 'Шип', 'Spikes:': 'Шипы:', 'Medpacs:': 'Аптечки:', 'Inventory:': 'В сумке:',
    'Spike  0': 'Шип  0', 'Spike  1': 'Шип  1', 'Take': 'Взять', 'Take all': 'Взять всё', 'Continue': 'Продолжить',
    'Skip': 'Пропустить', 'Close': 'Закрыть', 'Empty.': 'Пусто.', 'Locked.': 'Заперто.', 'Unlocked.': 'Открыто.',
    'Contents': 'Содержимое', 'Use Security': 'Взломать замок', 'Security check failed.': 'Не удалось вскрыть замок.', 'DC': 'СЛ',
    'Skills': 'Навыки', 'Level': 'Уровень', 'Vitality': 'Здоровье', 'Equipment': 'Снаряжение', 'Quantity': 'Кол-во',
    'Rank': 'Ранг', 'Bonus': 'Бонус', 'Total': 'Итог', 'Immunity': 'Иммунитет', 'Source': 'Источник',
    'Tap an item for details.': 'Коснитесь предмета.',
    'Use at the cockpit console to unlock the door.': 'Используйте на пульте в кабине, чтобы открыть дверь.',
    'Use at the medical bed to treat the Exile.': 'Примените у койки Изгнанника в медотсеке.',
    'This protection is always active.': 'Эта защита действует постоянно.', 'Expert Droid': 'Дроид-эксперт',
    'Strength': 'Сила', 'Dexterity': 'Ловкость', 'Constitution': 'Стойкость', 'Intelligence': 'Интеллект',
    'Wisdom': 'Мудрость', 'Charisma': 'Харизма', 'Computer Use': 'Компьютеры', 'Demolitions': 'Взрывчатка',
    'Stealth': 'Скрытность', 'Awareness': 'Внимание', 'Persuade': 'Убеждение', 'Repair': 'Ремонт',
    'Security': 'Взлом', 'Treat Injury': 'Лечение', 'Computer Spike': 'Компьютерный шип', 'Droid Hide': 'Корпус дроида',
    'Stun, Fear, Horror': 'Оглушение, страх, ужас', 'Paralysis': 'Паралич', 'Poison': 'Яд',
    'Plasteel Cylinder': 'Пласталевый цилиндр', 'Medical Storage Bin': 'Медицинский контейнер',
    'Feats': 'Способности', 'Blaster Integration': 'Встроенный бластер', 'Caution': 'Осторожность',
    'Droid Upgrade Class 1': 'Улучшение дроида: класс 1', 'Gear Head': 'Техник', 'Logic Upgrade': 'Улучшение логики',
    'Weapon Proficiency: Blaster Pistol': 'Владение бластерным пистолетом',
    'Battle': 'Бой', 'Round': 'Раунд', 'Paused': 'Пауза', 'Victory': 'Победа', 'Defeat': 'Поражение',
    'Attack': 'Атака', 'Power': 'Сила', 'Guard': 'Защита', 'Pause': 'Пауза', 'Retreat': 'Отступить',
    'Undo': 'Отменить', 'Retry': 'Повторить', 'Miss': 'Промах', 'Hit': 'Попадание', 'Critical': 'Крит. удар',
    'Queue': 'Очередь', 'Auto': 'Авто', 'Enemies': 'Враги', 'Defense': 'Защита', 'Damage': 'Урон', 'Full': 'Полно', 'HP': 'ОЗ',

    # Title, journal, gallery and campaign messages.
    'Choose your Exile': 'Выберите персонажа', 'Male': 'Мужчина', 'Female': 'Женщина',
    'Start on Peragus': 'Начать на Перагусе', 'Play prologue as T3-M4': 'Пройти пролог за T3-M4',
    'Rescue the Exile aboard the Ebon Hawk.': 'Спасите Изгнанника на борту «Эбенового ястреба».',
    'Skip the prologue and wake up on Peragus.': 'Пропустите пролог и очнитесь на Перагусе.',
    'Guardian': 'Хранитель', 'Sentinel': 'Страж', 'Consular': 'Консул', 'Portrait': 'Портрет',
    'Quick Character': 'Быстрое создание', 'Custom Character': 'Настроить персонажа',
    'Attributes': 'Характеристики', 'Choose a feat': 'Выберите способность',
    'Character name': 'Имя персонажа', 'Review character': 'Ваш персонаж', 'Review': 'Проверить',
    'Start game': 'Начало игры', 'Points left': 'Осталось очков', 'X: Recommended': 'X: Подобрать',
    'Check the point cost and rank limit.': 'Проверьте цену и предел ранга.',
    'Spend all 30 attribute points first.': 'Сначала распределите все 30 очков.',
    'Class skill: 1 point per rank.': 'Классовый навык: 1 очко за ранг.',
    'Cross-class skill: 2 points per rank.': 'Внеклассовый навык: 2 очка за ранг.',
    'Unused skill points carry over to level up.': 'Оставшиеся очки можно потратить при повышении уровня.',
    'Intelligence affects how many skill points you receive.': 'От интеллекта зависит число очков навыков.',
    'Lightsaber combat and high vitality.': 'Мастерство светового меча и высокое здоровье.',
    'Balanced combat and the most skill points.': 'Сбалансированный боец. Больше всего очков навыков.',
    'Force powers and a larger Force pool.': 'Способности Силы и большой запас её очков.',
    'Quick uses recommended choices. Custom lets you assign attributes, skills and a feat.':
        'Быстрое создание подберёт параметры само. При ручной настройке выберите характеристики, навыки и способность.',
    'Type to replace the suggested name. START: Review': 'Начните ввод, чтобы заменить имя. START: Проверить',
    'Maximum 18 characters.': 'Не больше 18 символов.', 'Enter a name.': 'Введите имя.',
    'Space': 'Пробел', 'X: Del': 'X: Стереть', 'Y: Random name': 'Y: Случайное имя', 'Y: More': 'Y: Подробнее',
    'Y: Prologue test saves': 'Y: Тестовые сохранения пролога',
    'Patient stable. This test ends here. Select New Game on the main menu to play the campaign.':
        'Пациент вне опасности. Тест завершён. Для прохождения кампании выберите «Новая игра» в главном меню.',
    'X: Main Menu (without saving)': 'X: В главное меню без сохранения',
    'Medpac used': 'Аптечка применена',
    'Find the engine room': 'Найдите машинное отделение',
    'Take the lift outside': 'На лифте выйдите наружу',
    'Search the proton missile': 'Осмотрите протонную ракету',
    'Return inside the ship': 'Вернитесь на корабль',
    'Mine the engine door': 'Взорвите дверь миной',
    'Check the hyperdrive': 'Проверьте гипердвигатель',
    'Repair the hyperdrive': 'Почините гипердвигатель',
    'Reconnect the port engine': 'Подключите левый двигатель',
    'Galaxy map: Peragus': 'Карта галактики: Перагус',
    'Sound': 'Звук', 'Active': 'Текущие', 'Read': 'Читать', 'Profile': 'Профиль', 'Slot': 'Ячейка',
    'No completed quests': 'Нет выполненных заданий', 'No active quests': 'Нет текущих заданий',
    'Journal entry removed': 'Запись удалена из журнала', 'Journal updated': 'Журнал обновлён',
    'Return to the main menu? Unsaved progress will be lost.': 'Выйти в главное меню? Несохранённый прогресс будет потерян.',
    'Movies': 'Ролики', 'Legal notices': 'Правовая информация',
    'The Harbinger approaches': 'Прибытие «Предвестника»', 'Docking at Peragus': 'Стыковка на Перагусе',
    'Khoonda - alternate footage': 'Кхунда: альтернативные кадры',
    'Cannot read the installed movies. Reinstall the full CIA.': 'Не удалось прочитать ролики. Переустановите полную версию CIA.',
    'Cannot play this movie. Check the movie files on the SD card.': 'Не удалось воспроизвести ролик. Проверьте файлы роликов на SD-карте.',
    'Copy movies/gallery.idx to the Deckwalk movies folder on the SD card.': 'Скопируйте movies/gallery.idx в папку Deckwalk/movies на SD-карте.',
    'No movies unlocked yet': 'Пока нет доступных роликов', 'X: Hide spoilers': 'X: Скрыть спойлеры',
    'X: Show all (spoilers)': 'X: Показать всё (спойлеры)',
    'Prologue': 'Пролог', 'Message': 'Сообщение', 'Tutorial': 'Обучение', 'Choose party': 'Выбор группы',
    'Next': 'Далее', 'More': 'Далее', 'Area Map': 'Карта местности', 'L / R: Zoom': 'L / R: Масштаб',
    'Galaxy Map': 'Карта галактики', 'A: Travel     B: Back': 'A: Лететь     B: Назад',
    'Game Over': 'Игра окончена', 'The End': 'Конец', 'A: Continue     B: Main Menu': 'A: Продолжить     B: Главное меню',
    'Unable to load area': 'Не удалось загрузить локацию', 'Unable to load turret': 'Не удалось загрузить турель',
    'Unable to load race': 'Не удалось загрузить гонку', 'Save could not be restored': 'Не удалось загрузить сохранение',
    'Select another slot or start a new game.': 'Выберите другую ячейку или начните новую игру.',
    'Unable to start campaign': 'Не удалось начать кампанию', 'Map unavailable': 'Карта недоступна',
    'Module entry failed': 'Не удалось войти в локацию', 'Missing SD movie:': 'Нет ролика на SD:',
    'Unable to start Pazaak': 'Не удалось начать партию в пазаак', 'Autosave failed': 'Ошибка автосохранения',

    # Party, character development and equipment.
    'Player': 'Игрок', 'Required': 'Обязательно', 'Selected': 'В группе',
    'Available': 'Доступен', 'Unavailable': 'Недоступен', 'Party locked': 'Состав группы закреплён',
    'Party changes are not allowed here.': 'Здесь нельзя менять состав группы.',
    'This character must stay in the party.': 'Этот персонаж должен быть в группе.',
    'Character is unavailable.': 'Персонаж недоступен.', 'Remove a party member first.': 'Сначала освободите место в группе.',
    'Required character unavailable.': 'Нужный персонаж недоступен.',
    'Could not add companion.': 'Не удалось добавить спутника.',
    'Confirm your party to continue.': 'Подтвердите состав группы.',
    'Bao-Dur': 'Бао-Дур', 'Handmaiden': 'Служанка', 'The Handmaiden': 'Служанка',
    'Disciple': 'Ученик', 'The Disciple': 'Ученик', 'Mira': 'Мира', 'Visas': 'Визас', 'Visas Marr': 'Визас Марр',
    'Hanharr': 'Ханхарр', 'Mandalore': 'Мандалор', 'Remote': 'Пульт', 'The Remote': 'Пульт',
    'Soldier': 'Солдат', 'Scout': 'Разведчик', 'Scoundrel': 'Негодяй', 'Jedi Guardian': 'Джедай-хранитель',
    'Jedi Consular': 'Джедай-консул', 'Combat Droid': 'Боевой дроид', 'Minion': 'Приспешник',
    'Tech Specialist': 'Техник', 'Jedi Weapon Master': 'Джедай-мастер оружия', 'Jedi Master': 'Мастер-джедай',
    'Jedi Watchman': 'Джедай-дозорный', 'Sith Marauder': 'Ситх-мародёр', 'Sith Lord': 'Лорд ситхов', 'Sith Assassin': 'Ситх-убийца',
    'Force': 'Сила', 'Force powers': 'Способности Силы', 'Light side': 'Свет', 'Dark side': 'Тьма', 'Neutral': 'Баланс',
    'Influence': 'Влияние', 'Fortitude': 'Стойкость', 'Reflex': 'Реакция', 'Will': 'Воля',
    'Armor bonus': 'Бонус брони', 'Attack effects': 'Модификатор атаки', 'Base stat': 'База',
    'Level up: Attributes': 'Уровень: характеристики', 'Level up: Skills': 'Уровень: навыки',
    'Level up: Feat': 'Уровень: способность', 'Level up: Force powers': 'Уровень: способности Силы',
    'Confirm level': 'Подтверждение уровня', 'Confirm level up': 'Подтвердите повышение уровня',
    'Level up available': 'Можно повысить уровень', 'Level up unavailable.': 'Повышение уровня недоступно.',
    'Not enough experience to advance.': 'Не хватает опыта для нового уровня.',
    'Level gained.': 'Уровень повышен.', 'Level up cancelled.': 'Повышение уровня отменено.',
    'Skill points carried': 'Запас очков навыков', 'Remaining': 'Осталось', 'Lv': 'Ур.',
    'A  Confirm choices     X  Start over': 'A  Подтвердить выбор     X  Начать заново',
    'Choose one permanent attribute increase.': 'Выберите характеристику для постоянного повышения.',
    'Melee accuracy and damage.': 'Точность и урон в ближнем бою.',
    'Ranged accuracy, Defense and Reflex saves.': 'Точность стрельбы, защита и спасброски реакции.',
    'Vitality, Fortitude saves and implant requirements.': 'Здоровье, спасброски стойкости и доступ к имплантатам.',
    'Skill points gained at each level.': 'Число очков навыков за каждый уровень.',
    'Force points, Force difficulty and Will saves.': 'Очки Силы, сложность сопротивления Силе и спасброски воли.',
    'Force points, opposite alignment costs and Persuade.': 'Очки Силы, затраты на чужую сторону Силы и убеждение.',
    'Class': 'Классовый', 'Cross-class': 'Внеклассовый', 'point / rank': 'очко за ранг', 'points / rank': 'очка за ранг',
    'Cost': 'Цена', 'Minimum level': 'Мин. уровень', 'Learned feat': 'Изученная способность',
    'Granted by equipment': 'Даётся снаряжением', 'Active form': 'Активна', 'A  Adopt form': 'A  Выбрать стиль',
    'Form active.': 'Стиль выбран.', 'Equip a lightsaber to use this form.': 'Для этого стиля нужен световой меч.',
    'See the upper screen for details.': 'Подробности на верхнем экране.',
    'Maximum rank reached.': 'Достигнут максимальный ранг.',
    'Insufficient points. X to continue.': 'Мало очков. X: продолжить.',
    'Left hand': 'Лев. кисть', 'Right hand': 'Прав. кисть', 'Left weapon': 'Оружие слева', 'Right weapon': 'Оружие справа',
    'Left II': 'Слева II', 'Right II': 'Справа II', 'Base damage': 'Баз. урон', '.5': ',5', 'Two hands': 'Двуручное',
    'Charges': 'Заряды', 'Saves': 'Спасброски', 'Base value': 'Баз. цена', 'Remove item': 'Снять предмет',
    'Upgradeable': 'Можно улучшить', 'Requires Constitution': 'Нужна стойкость', 'Available to equip': 'Можно надеть',
    'Restricted to another character.': 'Только для другого персонажа.',
    'Restricted by race or gender.': 'Не подходит по расе или полу.',
    'Higher base Constitution required.': 'Повысьте базовую стойкость.',
    'Restricted to another class.': 'Только для другого класса.', 'Restricted by alignment.': 'Мировоззрение не подходит.',
    'Required feat not learned.': 'Нет нужной способности.', 'Cannot equip this item.': 'Предмет нельзя надеть.',
    'Cannot equip on this character.': 'Персонаж не может это надеть.',
    'Cannot change armor during combat.': 'В бою нельзя менять броню.',
    'Incompatible equipment or weapon pair.': 'Снаряжение или оружие несовместимо.',
    'Weapon sets exchanged.': 'Комплект оружия сменён.',

    # Inventory, shops, workbench, locks and mines.
    'All items': 'Все предметы', 'Weapons': 'Оружие', 'Armor & gear': 'Броня и снаряжение',
    'Usable': 'Расходники', 'Upgrades': 'Улучшения', 'Quest items': 'Предметы заданий',
    'Buy': 'Купить', 'Sell': 'Продать', 'Container': 'Контейнер', 'Remains': 'Останки',
    'Mine': 'Мина', 'Locked': 'Заперто', 'Credits': 'Кредиты', 'credits': 'кр.', 'cr': 'кр.', 'Qty': 'Кол-во',
    'Tap title: filter': 'Фильтр: нажмите заголовок', 'Not enough credits or stock.': 'Не хватает кредитов или товара.',
    'This item cannot be sold.': 'Этот предмет нельзя продать.', 'Purchase completed.': 'Покупка совершена.',
    'Item sold.': 'Предмет продан.', 'Item acquired.': 'Получен предмет.', 'Nothing to take.': 'Нечего взять.',
    'Cannot use now.': 'Сейчас использовать нельзя.', 'No hostile target selected.': 'Вражеская цель не выбрана.',
    'Power unavailable or invalid target.': 'Способность недоступна или цель неверна.',
    'Inspect the item on the upper screen.': 'Осмотрите предмет на верхнем экране.',
    'No entries available.': 'Список пуст.', 'No entries': 'Список пуст', 'No available entries': 'Нет доступных вариантов',
    'Chemicals': 'Химикаты', 'Components': 'Компоненты', 'Lab station': 'Лаборатория', 'Workbench': 'Верстак',
    'Upgrade items': 'Улучшение предметов', 'Create items': 'Создание предметов', 'Break down': 'Разборка',
    'Upgrade slots': 'Ячейки улучшений', 'Empty slot': 'Пустая ячейка', 'Remove upgrade': 'Снять улучшение',
    'Installed upgrades': 'Установлено улучшений', 'Replacing': 'Заменить',
    'Power crystal': 'Кристалл Силы', 'Lens': 'Линза', 'Emitter': 'Излучатель', 'Energy cell': 'Энергоячейка',
    'Scope': 'Прицел', 'Power pack': 'Блок питания', 'Firing chamber': 'Камера', 'Grip': 'Рукоять',
    'Edge': 'Лезвие', 'Overlay': 'Покрытие', 'Underlay': 'Подкладка', 'Color crystal': 'Кристалл цвета',
    'Skill rank too low.': 'Слишком низкий ранг навыка.', 'Not enough materials.': 'Недостаточно материалов.',
    'Could not create item.': 'Не удалось создать предмет.', 'Item created.': 'Предмет создан.',
    'Remove upgrades first.': 'Сначала снимите улучшения.', 'Cannot recover materials.': 'Не удалось извлечь материалы.',
    'Item broken down.': 'Предмет разобран.', 'Already installed.': 'Уже установлено.',
    'A color crystal must remain installed.': 'Нельзя оставить меч без кристалла цвета.',
    'Incompatible upgrade.': 'Улучшение несовместимо.', 'Choose a different crystal.': 'Выберите другой кристалл.',
    'Item blueprint unavailable.': 'Чертёж предмета недоступен.', 'Cannot combine these upgrades.': 'Эти улучшения несовместимы.',
    'Could not remove upgrade.': 'Не удалось снять улучшение.', 'Could not split stack.': 'Не удалось разделить стопку.',
    'Upgrade installed.': 'Улучшение установлено.', 'Upgrade removed.': 'Улучшение снято.',
    'Recover': 'Снять', 'Disarm': 'Обезвредить', 'Bash': 'Выбить', 'Use key': 'Применить ключ', 'Blast': 'Взорвать',
    'Difficulty': 'Сложность', 'Demolitions rank too low.': 'Низкий ранг навыка «Взрывчатка».',
    'Cannot place mine.': 'Нельзя установить мину.', 'Mine placed.': 'Мина установлена.',
    'Demolitions training is required.': 'Нужен навык «Взрывчатка».',
    'Demolitions check failed.': 'Проверка навыка «Взрывчатка» провалена.',
    'This lock cannot be bashed.': 'Этот замок нельзя выбить.', 'No matching key in inventory.': 'В инвентаре нет нужного ключа.',
    'A key is required.': 'Требуется ключ.', 'Security training is required.': 'Нужен навык «Взлом».',
    'Tunneler unavailable.': 'Нет электронного взломщика.',
    'Recover the mine for reuse.': 'Снять мину, чтобы использовать её снова.',
    'Disable the mine without recovering it.': 'Обезвредить мину, не забирая её.',
    'Attempt to pick the lock using Security.': 'Попробовать открыть замок с помощью навыка «Взлом».',
    "Attack the lock with the party leader's equipped weapon.": 'Ударить по замку оружием лидера группы.',
    'Use a matching key from party inventory.': 'Использовать подходящий ключ из инвентаря группы.',
    'Use this mine to blast the lock open.': 'Взорвать замок этой миной.',
    'Security cannot pick this lock.': 'Навык «Взлом» не поможет открыть этот замок.',

    # Touch controls and combat.
    'A  Change': 'A  Сменить', 'A  Use / Equip': 'A  Использовать', 'A  Level up': 'A  Повысить',
    'A  Inspect': 'A  Осмотреть', 'A  Select': 'A  Выбрать', 'A  Equip': 'A  Надеть', 'A  Buy': 'A  Купить',
    'A  Sell': 'A  Продать', 'A  Take': 'A  Взять', 'A  Attempt': 'A  Попробовать', 'A  Upgrade': 'A  Улучшить',
    'A  Create': 'A  Создать', 'A  Break down': 'A  Разобрать', 'A  Modify': 'A  Изменить', 'A  Install': 'A  Установить',
    'A  Increase': 'A  Повысить', 'A  Add rank': 'A  +1 ранг', 'A  Learn': 'A  Изучить', 'A  Accept': 'A  Принять',
    'A  Remove': 'A  Убрать', 'A  Use': 'A  Применить', 'X  Swap sets': 'X  Смена оружия', 'X  Filter': 'X  Фильтр',
    'X  Abilities': 'X  Умения', 'X  Feats': 'X  Способности', 'X  Powers': 'X  Сила', 'X  Skills': 'X  Навыки',
    'X  Confirm': 'X  Подтвердить', 'X  Sell': 'X  Продать', 'X  Buy': 'X  Купить', 'X  Take all': 'X  Взять всё',
    'X  Character': 'X  Персонаж', 'X  Create': 'X  Создать', 'X  Break down': 'X  Разобрать', 'X  Upgrade': 'X  Улучшить',
    'X  Next': 'X  Далее', 'X  Restart': 'X  Заново', 'B  Cancel': 'B  Отмена', 'B  Back': 'B  Назад',
    'Y  More': 'Y  Далее', 'Y  Start': 'Y  К началу', 'X  Save unused points': 'X  Сохранить остаток очков',
    'Left / Right   Page': 'Влево / вправо: страница',
    'Shield Breaker': 'Пробой щита', 'Deflected': 'Отражено', 'Powers': 'Сила', 'Items': 'Предметы', 'Forms': 'Стили',
    'A Attack': 'A Удар', 'X Power': 'X Сила', 'Y Rapid': 'Y Серия', 'Y Flurry': 'Y Шквал',
    'ZL Sniper': 'ZL Снайп.', 'ZL Critical': 'ZL Крит.',
    'None available': 'Ничего нет', 'Unlimited': 'Без лимита', 'Prev': 'Назад', 'A  Queue': 'A  В очередь',
    'Up / Down: choose     Left / Right: tab': 'Вверх / вниз: выбор   Влево / вправо: вкладка',
    'Holding': 'Ожидание', 'Ready': 'Готов', 'Clear': 'Нет целей', 'm': 'м',
    'R Powers': 'R Сила', 'ZR Items': 'ZR Вещи', 'L Resume': 'L В бой', 'L Pause': 'L Пауза',
    'Rejoin': 'В бой', 'Hold': 'Ждать', 'Circle Pad: move    SELECT: rejoin': 'Circle Pad: движение    SELECT: в бой',
    'Up / Down: switch     Left / Right: target': 'Вверх / вниз: боец    Влево / вправо: цель',
    'B: undo / hold    Tap queued action to cancel': 'B: отмена / ждать   Коснитесь действия для отмены',
    'Determination (Shii-Cho Lightsaber Form)': 'Решимость (Шии-Чо)',
    'Contention (Makashi Lightsaber Form)': 'Противоборство (Макаши)',
    'Resilience (Soresu Lightsaber Form)': 'Стойкость (Соресу)',
    'Aggression (Ataru Lightsaber Form)': 'Агрессия (Атару)',
    'Perseverance (Shien Lightsaber Form)': 'Упорство (Шиен)',
    'Moderation (Niman Lightsaber Form)': 'Умеренность (Ниман)',
    'Ferocity (Juyo Lightsaber Form)': 'Свирепость (Джуйо)',
    'Force Channel': 'Поток Силы', 'Force Potency': 'Мощь Силы', 'Force Affinity': 'Единение с Силой', 'Force Mastery': 'Владение Силой',

    # Pazaak, swoop races and turret controls.
    'Bust': 'Перебор', 'Full board': 'Поле заполнено', 'Help': 'Справка', 'Chosen / owned': 'Выбрано / всего',
    'A  Add': 'A  Добавить', 'X  Remove': 'X  Убрать', 'Y  Clear': 'Y  Очистить', 'R  Fill': 'R  Заполнить',
    'L   Min': 'L   Мин.', 'R   Max': 'R   Макс.', 'D-pad: adjust    A: accept    B: quit': 'Крестовина: ставка    A: принять    B: выйти',
    'One hand card per turn': 'За ход можно сыграть одну карту с руки',
    'A   Play card': 'A   Сыграть', 'L   Stand': 'L   Хватит', 'R   End turn': 'R   Конец хода',
    'B   Forfeit': 'B   Сдаться', 'SELECT   Rules': 'SELECT   Правила', 'B   Close': 'B   Закрыть',
    'A   Next': 'A   Далее', 'B   Back': 'B   Назад', 'A   Quit': 'A   Выйти', 'A   Deal': 'A   Раздать',
    'How much do you wager?': 'Сколько вы ставите?', 'Maximum wager:': 'Макс. ставка:',
    'Are you sure you want to use this sidedeck?': 'Играть с этой дополнительной колодой?',
    'Choose Sidedeck': 'Выбор колоды', 'Select Card': 'Выберите карту', 'Play': 'Играть',
    'Available cards': 'Доступно', 'Chosen cards': 'Выбрано', 'Player Hand': 'Ваши карты', 'Opponent Hand': 'Карты соперника',
    'Play Card': 'Сыграть карту', 'Flip Hand Card': 'Перевернуть карту', 'End Turn': 'Конец хода', 'Stand': 'Хватит',
    'You win the set.': 'Вы выиграли раунд.', 'The opponent wins the set.': 'Соперник выиграл раунд.',
    'You have defeated your opponent!': 'Вы победили!', 'You have been defeated.': 'Вы проиграли.',
    'The set is tied.': 'Ничья в раунде.', 'Opponent': 'Соперник', 'Wager': 'Ставка', 'Clear Cards': 'Убрать карты',
    'Forfeit Game': 'Сдаться', 'Pazaak Rules': 'Правила пазаака',
    'Forfeit this race?': 'Сойти с дистанции?', 'Did not finish': 'Дистанция не пройдена', 'Finish': 'Финиш',
    'Impact!': 'Столкновение!', 'A  Launch': 'A  Старт', 'A  Shift now!': 'A  Переключите передачу!',
    'Boost': 'Ускорение', 'Airborne': 'В воздухе', 'Racing': 'Гонка',
    'A  Forfeit     B  Resume': 'A  Сойти с дистанции     B  Продолжить', 'A  Return': 'A  Вернуться',
    'Circle Pad  Steer    A  Shift    B  Jump': 'Circle Pad  Руль    A  Передача    B  Прыжок',
    'START  Pause / forfeit': 'START  Пауза / выход из гонки',
    'Fighters down': 'Сбито', 'Sith down': 'Убито ситхов', 'All targets destroyed': 'Все цели уничтожены',
    'Time elapsed': 'Время вышло', 'Turret disabled': 'Турель выведена из строя', 'Boarding party aboard': 'Враг на борту',
    'A    Continue': 'A    Продолжить', 'Lead: mint dot': 'Упреждение: точка',
    'Shoot barrels to hit nearby troops': 'Стреляйте по бочкам, чтобы задеть солдат рядом',
    'Circle Pad   Aim       L   Fine aim': 'Circle Pad   Прицел       L   Точная наводка',
    'Hold A or R to fire': 'Удерживайте A или R для стрельбы',
}

# Original, compact translations for the playable prologue. No copy of the
# English dialogue or journal is needed in the distributed converter.
PROLOGUE = {
    131384: 'Дверь в главный трюм', 74980: 'Пульт связи', 74994: 'Карта галактики',
    134048: 'Говорит «Эбеновый ястреб».', 130034: '[Пропустить пролог?]', 131380: '[Пропуск пролога...]',
    130730: '[Пропустить пролог.]', 118953: '[Пропустить пролог.]',
    130731: '[Продолжить пролог.]', 118954: '[Продолжить пролог.]',
    118950: '[В кабине «Эбенового ястреба» остался один T3-M4. Бортовые компьютеры наперебой подают знакомые дроиду сигналы тревоги.]',
    118951: '[Основное питание отключено. Двигатели остановлены. Множественные пробоины корпуса. Защитные двери закрыты. Сбой компьютеров. Угроза столкновения.]',
    130035: '[Изгнанница в медотсеке, в критическом состоянии. Без медицинской помощи она долго не протянет.]',
    125647: '[Изгнанник в медотсеке, в критическом состоянии. Без медицинской помощи он долго не протянет.]',
    125645: '[После жестокой битвы «Эбеновый ястреб» дрейфует в космосе. Почти весь экипаж погиб или при смерти.]',
    125643: '[Гипердвигатель повреждён. Восстановите питание, чтобы запустить двигатели и пристыковаться для ремонта к шахтёрской станции Перагус.]',
    118952: '[Теперь только дроид-астромеханик T3-M4 может спасти раненого джедая и «Эбеновый ястреб».]\n\n[Вернитесь сюда в любой момент, чтобы пропустить пролог.]',
    75006: '[Вам встретится много контейнеров, в том числе запертых. Шипы позволяют взламывать терминалы и, например, открывать с их помощью двери.]',
    74971: '[Неудача] Не хватает шипов. Откройте пласталевый цилиндр в этой комнате и возьмите шип.',
    74972: '[Успех] Вы взломали компьютер в кабине «Эбенового ястреба», обойдя основные функции пульта.',
    124799: '[Дверь в коридоре за вами открылась. Теперь вы можете пройти в другие отсеки корабля.]',
    131373: '[Здесь больше нечего делать.]', 74977: '[Компьютеры] Взломать систему [1 шип]',
    74978: 'Открыть дверь в главный трюм.', 74975: 'Выйти из системы.',
    75005: '[За дверью главный трюм «Эбенового ястреба». Из-за пробоины в корпусе дверь заблокирована. Поищите аварийный выключатель в отсеке связи позади вас.]',
    123740: '[На карте галактики видно, что вы рядом с шахтёрской колонией Перагус. После ремонта гипердвигателя здесь можно будет выбрать планету назначения.]',
    125639: 'Изгнанник', 75093: 'Дверь с простым замком',
    75011: '[Некоторые двери можно выбить, разрезать световым мечом или резаком. Для других потребуется навык «Взлом».]',
    124187: '[Вы нашли аптечки. Используйте одну из них, чтобы спасти жизнь человеку на койке в медотсеке.]',
    117970: '[Изгнанница в критическом состоянии. Чтобы помочь ей, нужна аптечка.]',
    117973: '[Успех] Изгнанница вне опасности. Для полного выздоровления ей потребуется помощь медиков на станции Перагус.',
    117971: '[Изгнанник в критическом состоянии. Чтобы помочь ему, нужна аптечка.]',
    117972: '[С помощью аптечки можно стабилизировать состояние пациента.]',
    117974: '[Успех] Изгнанник вне опасности. Для полного выздоровления ему потребуется помощь медиков на станции Перагус.',
    117975: '[Помощь уже оказана. Здесь больше нечего делать. Для полного выздоровления потребуется помощь медиков на станции Перагус.]',
    117977: '[Лечение] Применить аптечку.', 117976: 'Ничего не делать.',
    132190: 'Доп. задание: оказать первую помощь', 132192: 'Спасти «Эбеновый ястреб»',
    132431: 'Задание выполнено.', 132432: 'Выберите Перагус на карте галактики.',
    132433: 'Почините гипердвигатель.', 132434: 'Поищите запчасти для гипердвигателя внутри и снаружи корабля.',
    132435: 'Взорвите дверь в машинное отделение с помощью мины, чтобы попасть к гипердвигателю.',
    132436: 'Не забудьте осмотреть другой борт корабля.', 132437: 'Извлеките мину из протонной ракеты.',
    132438: 'Поднимитесь на лифте на обшивку корабля. Найдите мину для подрыва двери в машинное отделение.',
    132439: 'Откройте дверь в главный трюм с пульта связи.', 132440: 'Откройте пласталевый цилиндр и возьмите компьютерный шип.',
    132441: 'Это левый борт «Эбенового ястреба».', 132442: 'Это правый борт «Эбенового ястреба».',
    132443: 'Это машинное отделение.', 132444: 'Это кабина пилота.', 132445: 'Это каюта правого борта.',
    132446: 'Это служебный лифт.', 132447: 'Это медотсек.', 132448: 'Это грузовой отсек.',
    132449: 'Это гараж.', 132450: 'Это главный трюм.', 132451: 'Откройте дверь.', 132452: 'Идите прямо.',
    132453: 'Поверните направо.', 132454: 'Поверните налево.', 132455: 'Развернитесь.',
    130498: 'В медотсеке вы обнаружили раненого. Найдите аптечку, чтобы ему помочь.',
    130499: 'В медотсеке вы обнаружили раненую. Найдите аптечку, чтобы ей помочь.',
    130500: 'Вы нашли аптечку. Используйте её в медотсеке.',
    130501: 'Опасность миновала. Для полного выздоровления нужна помощь медиков со станции Перагус.',
    130502: 'Изгнанник в медотсеке при смерти. Помогите ему аптечкой. Для полного выздоровления нужна помощь медиков со станции Перагус.',
    130503: 'Изгнанница в медотсеке при смерти. Помогите ей аптечкой. Для полного выздоровления нужна помощь медиков со станции Перагус.',
    130504: 'Лечение продолжат врачи станции Перагус.',
    130510: 'Повреждённый «Эбеновый ястреб» дрейфует среди астероидов. Почините гипердвигатель, чтобы вернуть питание и добраться до станции Перагус для ремонта.',
    5975: 'Одноразовые шипы перегружают защиту компьютера потоком ложных данных. Чем выше навык «Компьютеры», тем меньше шипов требуется для взлома.',
    38943: 'Аптечка нужна для лечения ран и не подходит дроидам. Лечит 10 очков здоровья плюс модификатор мудрости и значение навыка «Лечение».',
}

# Short command labels leave room for checks and spike costs on the touch screen.
_TERMINAL = {
    74452: 'МЕДОТСЕК СТАНЦИИ «ПЕРАГУС»\nАварийная блокировка.\nВыберите команду.',
    74453: 'УПРАВЛЕНИЕ МЕДОТСЕКОМ\nАварийная блокировка.\nВыберите команду.',
    74454: 'На лабораторном столе рядом с терминалом можно изготовить медикаменты.',
    74455: 'Склад медикаментов открыт.\nМедотсек по-прежнему заблокирован.',
    74456: 'Дверь в морг открыта.\nМедотсек по-прежнему заблокирован.',
    74457: 'Камера работает.\nМедотсек по-прежнему заблокирован.',
    74458: 'Странно. Камера всё время направлена на резервуар с кольто, в котором вы очнулись.',
    74459: 'Все пациенты поступили с тяжёлыми плазменными ожогами. После последней процедуры все, кроме пациента № 3, погибли. У пациента № 3 едва прощупывается пульс.',
    74460: 'Во все резервуары ввели необычно большую дозу снотворного. Выжил только пациент № 3. Кто назначил препарат, не указано.',
    74461: '[Лечение] Во все резервуары, в том числе в третий, ввели смертельную дозу снотворного. Кто назначил препарат, не указано.',
    74462: '[Компьютеры] Не хватает шипов для взлома.',
    74463: '[Компьютеры] Команда поступила с другого терминала на станции. Его номер: 34-103. Определить, где он находится, не удалось, но при подключении вы узнаете его по коду.',
    74464: 'РЕЗЕРВУАРЫ С КОЛЬТО\n1: пациент погиб.\n2: пациент погиб.\n3: пациент выздоровел.\n4: пациент погиб.\n5: пациент погиб.',
    74465: 'МЕДИЦИНСКИЙ ЖУРНАЛ\n253-12: три дня назад\n253-15: два дня назад\n253-18: вчера',
    74467: 'Выйти из системы.', 74468: 'Управление медотсеком.', 74469: 'Проверить запасы медикаментов.',
    74470: '[Компьютеры] Открыть склад. [0 шипов]', 74471: 'Открыть дверь в морг.',
    74472: 'Камера в морге.', 74473: 'Камера в медотсеке.', 74474: 'Истории болезни.',
    74475: 'Проверить последнее назначение.', 74476: '[Лечение] Проверить последнее назначение.',
    74477: '[Компьютеры] Найти источник команды. [1 шип]',
    74479: '[Компьютеры] Повторить поиск. [0 шипов]', 74480: 'Состояние пациентов.',
    74481: 'Медицинский журнал.', 74482: 'Запись 253-18.', 74483: 'Запись 253-15.',
    74484: 'Запись 253-12.', 74486: 'В главное меню терминала.',
    76464: 'Запись 253-11: дроиды «Эбенового ястреба».',
    77796: 'Запись: боевой корабль ситхов.', 77946: 'Запись: выживший ситх.',
    114024: 'АКАДЕМИЯ СИТХОВ: КАРЦЕР\nВведите команду:',
    114038: 'АКАДЕМИЯ СИТХОВ: ТРЕНИРОВОЧНЫЙ ЗАЛ\nВведите команду:',
    126873: 'ПУЛЬТ УПРАВЛЕНИЯ ТУРЕЛЯМИ\nВведите команду:',
}
_TERMINAL[74466] = _TERMINAL[74465]
_TERMINAL[74478] = _TERMINAL[74477]
_TERMINAL[74485] = _TERMINAL[74467]

# Same adaptations as the native prologue exporter. Keep the unabridged
# references too, since another screen can use the full string.
def _adapt(ref, text, english=False):
    if ref in (125645, 125643, 118952, 74969, 74970):
        return text.split('\n\n')[0].strip()
    if ref == 123747 and english:
        return text.replace(' by pressing A', '')
    if ref == 75011 and '. ' in text:
        return text.rsplit('. ', 1)[0] + '.]'
    if text.startswith('(Prologue) ') or ref in (132190, 132192):
        return re.sub(r'^\([^)]*\)\s*', '', text)
    return text


def _alphabet(out):
    from PIL import Image, ImageDraw, ImageFont

    override = os.getenv('DECKWALK_FONT')
    for name in ([override] if override else ['arial.ttf', 'DejaVuSans.ttf']):
        try:
            font = ImageFont.truetype(name, 13)
        except OSError:
            continue
        if bytes(font.getmask('Я')) != bytes(font.getmask('Ж')):
            break
    else:
        raise ValueError('Set DECKWALK_FONT to the path of a Latin/Cyrillic TrueType font')
    tile = Image.new('L', (14, 14))
    draw = ImageDraw.Draw(tile)
    for codes in (range(0xa0, 0x180), range(0x400, 0x492)):
        for code in codes:
            ch = chr(code)
            width = max(2, min(14, round(font.getlength(ch))))
            tile.paste(0, (0, 0, 14, 14))
            draw.text((0, 11), ch, fill=255, font=font, anchor='ls')
            out.write(bytes([width]))
            out.write(tile.tobytes())


def _hash(key):
    value = 2166136261
    for byte in key.encode('ascii'):
        value = (value ^ byte) * 16777619 & 0xffffffff
    return value


def _table(out, profile, translations):
    # Small UI dictionaries stay resident. The campaign keeps only a sorted
    # hash/offset index in RAM, and verifies the exact key on every cache miss.
    stream = len(translations) > 16384 or sum(len(k)+len(v.encode())+2 for k,v in translations.items()) > 4*1024*1024
    pool = bytearray()
    pairs = bytearray()
    for key in sorted(translations, key=_hash if stream else None):
        text = translations[key]
        if not key or not text or '\0' in key or '\0' in text:
            raise ValueError('Invalid text pack string')
        start = len(pool)
        pool.extend(key.encode('ascii') + b'\0')
        pairs.extend(pack('<II', _hash(key), start) if stream else pack('<II', start, len(pool)))
        pool.extend(text.encode('utf-8') + b'\0')
        if stream and len(pool)-start > 16384:
            raise ValueError('Translated record exceeds 16 KiB')
    if not 0 < len(translations) <= 131072 or len(pool) > 32*1024*1024:
        raise ValueError('Text pack is empty or exceeds 3DS limits')
    out.write(pack('<4sIII', b'DWL2' if stream else b'DWL1', profile, len(translations), len(pool)))
    out.write(pairs)
    out.write(pool)


def write_languages(out, res, localized):
    """Last scene section; the converter can seek directly to its TLK index."""
    count, = unpack_from('<I', res.tlk, 12)
    if not _references:
        raise ValueError('No localized strings recorded while exporting the scene')
    translations = RUSSIAN.copy()
    index = bytearray()
    source = memoryview(res.tlk)
    start, = unpack_from('<I', source, 16)
    translations.update(prompts.RUSSIAN)
    translations.update({'Solo': 'Одиночный режим', 'Campaign text / Russian interface': 'Кампания и меню на русском',
                         'The Exile (female)': 'Изгнанница', 'Footlocker': 'Сундук',
                         'Ebon Hawk - Interior': 'Эбеновый ястреб - внутри', 'Ebon Hawk - Exterior': 'Эбеновый ястреб - снаружи'})
    from story import dialog_text
    # DLG/JRL export preserves name tokens, legacy labels substitute them, and
    # scripted messages read directly from the TLK. Index each distinct spelling.
    ascii_map = bytes(range(128)) + bytes(39 if i == 0x92 else 45 if i in (0x96, 0x97) else 32 for i in range(128, 256))
    for ref in range(count):
        off, size = unpack_from('<II', source, 48 + 40*ref)
        if not size or ref in prompts.ENGLISH:
            continue
        raw = bytes(source[start+off:start+off+size])
        keys = (dialog_text(pack('<II', 4, ref), 0, res.tlk), _references.get(ref), raw.translate(ascii_map).decode('ascii'))
        for key in dict.fromkeys(keys):
            if not key or '\0' in key:
                continue
            index.extend(pack('<II', ref, crc32(raw)))
            index.extend(key.encode('ascii') + b'\0')
            if ref in PROLOGUE:
                translations[key] = PROLOGUE[ref]
                alias = _adapt(ref, key, True)
                if alias != key:
                    translations[alias] = _adapt(ref, PROLOGUE[ref])
    for key, text in prompts.RUSSIAN.items():
        if '\n\n' in key:
            translations[key.split('\n\n')[0]] = text.split('\n\n')[0]
    _references.clear()
    if len(index) > 16*1024*1024:
        raise ValueError('TLK reference index exceeds 3DS limits')
    profile = crc32(index, count)
    _alphabet(out)
    _table(out, profile, translations)
    out.write(pack('<I', len(index)))
    out.write(index)
    out.write(pack('<4sIII', b'IDX1', profile, count, len(index)))
    print(f'Text: English, Russian interface and prologue ({len(translations)} keys)')


# A translated TLK often still has language ID 0, notably for Russian mods.
# Choose the legacy code page explicitly rather than trusting that field.
LANGUAGES = {
    'ru': ('cp1251', 'Изгнанник'), 'fr': ('cp1252', "l'Exilé"), 'de': ('cp1252', 'der Verbannte'),
    'es': ('cp1252', 'el Exiliado'), 'it': ('cp1252', "l'Esule"), 'pl': ('cp1250', 'Wygnaniec'),
    'pt': ('cp1252', 'o Exilado'), 'cs': ('cp1250', 'Vyhnanec'), 'uk': ('cp1251', 'Вигнанець'),
    'tr': ('cp1254', 'Sürgün'),
}
# Legends names as used by Russian Wookieepedia. Replace inflected forms
# rather than forcing the nominative into dialogue and objective descriptions.
_SHIP = {'ый': 'Эбеновый', 'ого': 'Эбенового', 'ому': 'Эбеновому', 'ом': 'Эбеновом', 'ым': 'Эбеновым'}
_SKILLS = {'Computer': 'Компьютеры', 'Computer Use': 'Компьютеры', 'Repair': 'Ремонт',
           'Persuade': 'Убеждение', 'Awareness': 'Внимание', 'Security': 'Взлом',
           'Treat Injury': 'Лечение', 'Demolitions': 'Взрывчатка', 'Stealth': 'Скрытность',
           'Success': 'Успех', 'Failure': 'Неудача', 'Force Persuade': 'Убеждение Силой',
           'Lie': 'Ложь', 'Intelligence': 'Интеллект', 'Wisdom': 'Мудрость'}
_CHECK = re.compile(r'^\[(' + '|'.join(_SKILLS) + r')\]\s*', re.I)
_SKILLS = {key.lower(): value for key, value in _SKILLS.items()}


def _russian(text, key):
    def ship(m):
        name = _SHIP[m[1].lower()] + ' ' + m[2].lower()
        return name.upper() if m[0].isupper() else name

    text = re.sub(r'\bч[её]рн(ый|ого|ому|ом|ым) (ястреб(?:а|у|е|ом)?)\b', ship, text, flags=re.I)
    text = re.sub(r'\bАттон', 'Эттон', text).replace('АТТОН', 'ЭТТОН')
    text = text.replace('колто', 'кольто').replace('Колто', 'Кольто').replace('КОЛТО', 'КОЛЬТО')
    check = _CHECK.match(key)
    if check:
        label = _SKILLS[check[1].lower()]
        # A price or second check may be the only bracket the translation kept.
        text = re.sub(r'^\[(?:Компьютер(?:ы)?|Ремонт|Убеждение(?: Сил[ыо]й?)?|Бдительность|Внимание|'
                      r'Взлом|Лечение|Обработка ран|Взрывчатка|Скрытность|Успе(?:х|шно)|Неудач(?:а|но)|'
                      r'Ложь|Интеллект|Мудрость)\]\s*', '', text, count=1, flags=re.I)
        text = f'[{label}] {text}'
    return re.sub(r'(<(?:FullName|FirstName|LastName|PlayerName)>)(?=[А-Яа-яЁё])', r'\1 ', text, flags=re.I)


def _decode(raw, encoding, language, key):
    text = clean(raw.decode(encoding, 'replace'))
    if language == 'ru' and text:
        text = _russian(text, key)
    # Campaign dialogue and journal entries expand names at display time.
    # Only the legacy prologue uses pre-expanded keys with a fixed identity.
    if 'the exile' in key.lower():
        text = re.sub(r'<(?:FullName|FirstName|LastName|PlayerName)>', LANGUAGES[language][1], text, flags=re.I)
    if '<CUSTOM30>' not in key:
        text = text.replace('<CUSTOM30>', '1')
    return re.sub(r'[^\n -~\u00a0-\u017f\u0400-\u0491]', '?', text)


def convert(scene, tlk_path, language, encoding=None, inline=None):
    with scene.open('rb') as f:
        f.seek(-16, 2)
        magic, profile, count, size = unpack_from('<4sIII', f.read(16))
        if magic != b'IDX1' or size > 16*1024*1024:
            raise ValueError('Expected scene.bin with a text index; run the current converter first')
        f.seek(-16-size, 2)
        index = f.read(size)
        if crc32(index, count) != profile:
            raise ValueError('Damaged scene.bin text index')
    tlk = tlk_path.read_bytes()
    if len(tlk) < 20 or tlk[:8] != b'TLK V3.0':
        raise ValueError('Expected a PC dialog.tlk (TLK V3.0)')
    actual, start = unpack_from('<II', tlk, 12)
    if actual != count or not 20+40*actual <= start <= len(tlk):
        raise ValueError(f'Expected {count} TLK records; use the same game and TSLRCM version as scene.bin')
    codec = encoding or LANGUAGES[language][0]
    translations = {}
    source = memoryview(tlk)
    pos = 0
    while pos < size:
        ref, original = unpack_from('<II', index, pos)
        end = index.index(0, pos+8)
        key = index[pos+8:end].decode('ascii')
        pos = end+1
        if ref >= count:
            raise ValueError(f'Invalid StringRef {ref} in scene.bin')
        off, length = unpack_from('<II', tlk, 20 + 40*ref + 28)
        if not length:
            continue
        if start+off+length > len(tlk):
            raise ValueError(f'Truncated TLK string {ref}')
        raw = source[start+off:start+off+length]
        if crc32(raw) == original:
            continue
        if language == 'ru' and ref in _TERMINAL:
            text = clean(_TERMINAL[ref])
        elif language == 'ru' and (key in RUSSIAN or ref in PROLOGUE):
            # Leave native control hints, skill names and prologue copy in the scene.
            continue
        else:
            text = _decode(bytes(raw), codec, language, key)
        if not text or text == key:
            continue
        translations[key] = text
        alias = _adapt(ref, key, True)
        if alias != key:
            translations[alias] = _adapt(ref, text) or text
    if inline:
        # Restored conversations may embed a literal instead of a TLK reference.
        for key, value in json.loads(inline.read_text('utf-8')).items():
            if key not in prompts.RUSSIAN:
                text = _decode(value.encode(), 'utf-8', language, key)
                if text and text != key:
                    translations[key] = text
    if not translations:
        raise ValueError('No translated strings found in this TLK')
    path = scene.parent / 'languages' / (language + '.dwl')
    path.parent.mkdir(exist_ok=True)
    temp = path.with_suffix('.tmp')
    with temp.open('wb') as out:
        _table(out, profile, translations)
    temp.replace(path)
    print(f'{len(translations)} translated keys: {path}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description='Convert a translated PC dialog.tlk to a Deckwalk SD text pack.')
    parser.add_argument('--scene', type=Path, required=True, help='Prepared 3ds/Deckwalk/scene.bin')
    parser.add_argument('--tlk', type=Path, required=True, help='Translated dialog.tlk matching this installation')
    parser.add_argument('--language', required=True, choices=LANGUAGES)
    parser.add_argument('--inline', type=Path, help='Additional UTF-8 JSON mapping for dialogue without StringRefs')
    parser.add_argument('--encoding', help='Override the usual code page, e.g. cp1251 for Russian or utf-8')
    args = parser.parse_args()
    try:
        convert(args.scene, args.tlk, args.language, args.encoding, args.inline)
    except (OSError, ValueError, LookupError) as error:
        parser.error(str(error))
