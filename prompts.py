"""Native controls for both platform branches of the PC campaign and tutorial.2da."""
from struct import pack, unpack_from


# Script conditions may select either branch. Keep StringRefs, dialogue edges,
# timing and VO metadata; change only the displayed instruction.
PROMPTS = {
    (130726, 130727): ('Move T3-M4 with the Circle Pad. Look around with the C Stick. Press SELECT to switch between first and third person. Hold B to run.',
                      'Ведите T3-M4 с помощью Circle Pad. Осматривайтесь с помощью C Stick. SELECT меняет вид от первого или третьего лица. Для бега удерживайте B.'),
    (130735, 130736): ('Approach the Plasteel Cylinder or Communications Console. Press Right on the D-pad or tap Next to change targets. Press A or tap the target name to interact.',
                      'Подойдите к пласталевому цилиндру или пульту связи. Для смены цели нажмите вправо на крестовине или коснитесь кнопки «Далее». Для действия нажмите A или коснитесь названия цели.'),
    (123743, 123744): ('New quests! Press X or tap the book icon to open the journal.', 'Новые задания! Нажмите X или коснитесь значка книги, чтобы открыть журнал.'),
    (130036, 130037): ('Press ZL or tap the map icon to see the area. Use L and R to zoom.', 'Нажмите ZL или коснитесь значка карты. Меняйте масштаб кнопками L и R.'),
    (123746, 123747): ('Press A to take the computer spike from the container. Use it at the nearby terminal.', 'Нажмите A, чтобы взять компьютерный шип из контейнера. Он понадобится у соседнего терминала.'),
    (124798, 74969): ('EBON HAWK COMMUNICATIONS CONSOLE\nDAMAGED - PRIMARY SYSTEMS OFFLINE\n\nPress A to continue.', 'ПУЛЬТ СВЯЗИ «ЭБЕНОВОГО ЯСТРЕБА»\nПОВРЕЖДЁН. ОСНОВНЫЕ СИСТЕМЫ ОТКЛЮЧЕНЫ\n\nНажмите A, чтобы продолжить.'),
    (130029, 74970): ('You need a computer spike to access this console.\n\nUse Up and Down on the D-pad to highlight a reply, then press A. You can also tap the highlighted reply.', 'Для доступа к пульту нужен компьютерный шип.\n\nВыберите ответ кнопками вверх и вниз на крестовине. Нажмите A или коснитесь выделенного ответа.'),
    (124803,): ('Access cockpit cameras.', 'Включить камеры кабины.'),
    (124183, 124184): ('Use Up and Down to select a reply, L and R to turn pages, and A to confirm. You can also tap the highlighted reply.', 'Выберите ответ кнопками вверх и вниз. L и R листают страницы. Нажмите A или коснитесь выделенного ответа.'),
    (124181, 124182, 127990, 127991, 131269): ('3C-FD has joined your party. Tap a party member on the lower screen to control them. Tap the minimap to switch between Solo and Follow.', '3C-FD теперь в группе. Коснитесь имени спутника на нижнем экране, чтобы взять управление. Коснитесь мини-карты, чтобы переключаться между одиночным и групповым режимами.'),
    (130507, 130508, 131270, 38066): ('Tap a party member to switch characters. Tap the minimap to toggle Solo mode.', 'Для смены персонажа коснитесь имени спутника. Для смены одиночного и группового режима коснитесь мини-карты.'),
    (124804, 124805): ('Tap the minimap for Solo mode, then select 3C-FD and move him to the security console to open the door.', 'Коснитесь мини-карты для одиночного режима. Выберите 3C-FD и подведите его к пульту охраны, чтобы открыть дверь.'),
    (125712, 125713): ('Place a droid at each engine panel. Tap the minimap for Solo mode and send 3C-FD to the opposite panel.', 'У каждого пульта двигателя нужен дроид. Коснитесь мини-карты для одиночного режима и отправьте 3C-FD к другому пульту.'),
    (124793, 124794, 49018): ('Tap the blaster icon for Equipment. Select a slot with A, choose an item and press A to equip it.', 'Коснитесь значка бластера для выбора снаряжения. Нажмите A на ячейке, выберите предмет и снова нажмите A.'),
    (130047, 130048): ('Equip a blaster before fighting the sensor droids. Tap the blaster icon and choose a weapon slot.', 'Перед боем с дроидами оснастите T3-M4 бластером. Коснитесь значка бластера и выберите ячейку оружия.'),
    (126827, 126828, 126841): ('You found a droid flamethrower. Tap the blaster icon and select a special weapon slot to equip it.', 'Вы нашли огнемёт для дроида. Коснитесь значка бластера и выберите ячейку особого оружия.'),
    (74999, 126834, 126839, 126840): ('The keycard opened this locker. Tap the blaster icon to equip the impact armor you found.', 'Карта доступа открыла шкафчик. Коснитесь значка бластера, чтобы надеть найденную ударную броню.'),
    (124783, 124784): ('Keep a melee weapon and a ranged weapon in different sets. Press X on the Equipment screen to switch sets.', 'Держите оружие ближнего и дальнего боя в разных комплектах. Нажмите X в меню снаряжения для смены комплекта.'),
    (128553, 123737, 49024): ('If you cannot pick a lock, select Bash and press A to force it open. Some locks cannot be broken.', 'Если не удаётся взломать замок, выберите силовой взлом и нажмите A. Не каждый замок можно разбить.'),
    (127843, 126838): ('This lock is difficult. Select a security tunneler from the list and press A to improve your chances.', 'Это сложный замок. Выберите в списке электронную отмычку и нажмите A для повышения шанса на успех.'),
    (128196, 128197): ('Repair kits restore droid health. Press Y to open Inventory, choose a repair kit and press A.', 'Ремкомплекты восстанавливают здоровье дроидов. Нажмите Y, выберите ремкомплект в инвентаре и нажмите A.'),
    (130030, 132456): ('The hyperdrive is ready. Select Peragus on the galaxy map and press A to travel.', 'Гипердвигатель готов. Выберите Перагус на карте галактики и нажмите A для перелёта.'),
    (124781, 124782, 132460, 49016, 49019): ('In combat, use Left and Right to select an enemy and Up and Down to switch characters. Press A to queue an attack or B to undo it.', 'В бою выбирайте противника кнопками влево и вправо, бойца группы - вверх и вниз. A добавляет атаку в очередь, B отменяет её.'),
    (124786, 124787, 49008): ('Press L to pause combat. Queue actions for your party, then press L again to resume.', 'Нажмите L, чтобы приостановить бой. Отдайте приказы группе и снова нажмите L, чтобы продолжить.'),
    (124788, 124789, 49010): ('Grenades can hit several enemies. In combat press ZR, select a grenade and press A to queue the throw.', 'Граната может поразить нескольких врагов. В бою нажмите ZR, выберите гранату и нажмите A для броска.'),
    (49009,): ('During combat, use X, Y or ZL for a learned combat feat. The buttons below the queue show your available attacks.', 'В бою нажмите X, Y или ZL для применения изученного приёма. Доступные атаки показаны под очередью действий.'),
    (49011,): ('Open Inventory with Y, choose a mine and press A to place it.', 'Нажмите Y, выберите мину в инвентаре и нажмите A для установки.'),
    (49012, 49013, 49014): ('In combat, press R for Force powers or ZR for items. Use Up and Down to select an action and A to queue it.', 'В бою нажмите R для выбора сил или ZR для предметов. Выберите действие кнопками вверх и вниз и нажмите A.'),
    (49015,): ('Tap a tab on the lower screen. Y opens Inventory, X opens the Journal, ZR opens Character and START opens Options.', 'Коснитесь вкладки на нижнем экране. Y - инвентарь, X - журнал, ZR - персонаж, START - настройки.'),
    (49017,): ('Use the Circle Pad to steer. Press A to launch or shift and B to jump.', 'Управляйте свупом с помощью Circle Pad. A - старт и смена передачи, B - прыжок.'),
    (49021, 49022): ('Press A to queue an attack. Your character performs queued attacks, feats, powers and item actions in order.', 'Нажмите A, чтобы добавить атаку в очередь. Персонаж выполнит атаки, приёмы, силы и действия с предметами по порядку.'),
    (49023,): ('Tap a queued action to cancel it. B removes the last action.', 'Коснитесь действия в очереди, чтобы отменить его. B отменяет последнее действие.'),
    (49025, 49026): ('Choose a target with Left or Right and press A to attack. Your character keeps fighting automatically.', 'Выберите цель кнопками влево и вправо. Нажмите A для атаки. Персонаж продолжит бой автоматически.'),
    (49028, 48222): ('Move with the Circle Pad. Look around with the C Stick. Press SELECT to change view.', 'Circle Pad - движение. C Stick - обзор. SELECT - смена вида.'),
    (48223,): ('Approach the space suit and press A to interact.', 'Подойдите к скафандру и нажмите A.'),
    (48224,): ('Help T3-M4 repair the Ebon Hawk. Use the Circle Pad to move and A to interact.', 'Помогите T3-M4 починить «Эбеновый ястреб». Circle Pad - движение, A - действие.'),
    (48226,): ('Take the spike from the cockpit container. Approach the communications console and press A to use it.', 'Возьмите шип из контейнера в кабине. Подойдите к пульту связи и нажмите A.'),
    (48629,): ('Medpacs restore health. Press Y, select a medpac and press A to use it.', 'Аптечки восстанавливают здоровье. Нажмите Y, выберите аптечку и нажмите A.'),
}

ENGLISH = {ref: en for refs, (en, _) in PROMPTS.items() for ref in refs}
RUSSIAN = {en: ru for en, ru in PROMPTS.values()}


def write_dialog(out, tlk):
    """Redirect direct TLK lookups too, without modifying the source or save profile."""
    count, start = unpack_from('<II', tlk, 12)
    base = out.tell()
    out.write(tlk)
    for ref, text in ENGLISH.items():
        if ref >= count:
            continue
        data = text.encode('ascii')
        end = out.tell()
        out.seek(base + 48 + 40*ref)
        out.write(pack('<II', end-base-start, len(data)))
        out.seek(end)
        out.write(data)
