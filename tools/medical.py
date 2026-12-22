"""Compile the 001EBO medical room encounter for medical.c."""
from struct import pack

from module import fields


def write_medical(out, res, localized):
    tlk = res.tlk
    git = res.get('001ebo', 2023)
    area = fields(git)

    def placements(group, ref):
        for index, node in enumerate(area[group]):
            place = fields(git, node)
            if place['templateresref'] == ref:
                yield index, (place['x'], place['y'])

    (_, storage), = placements('placeable list', 'g_tresmilhig009')
    (_, bed), = placements('placeable list', 'body_invis001')
    # The outer lock leads from the Main Hold to the corridor, the inner one to the bed.
    gates = sorted(placements('door list', 'sw_door_hhead005'), reverse=True,
                   key=lambda g: (g[1][0]-bed[0])**2 + (g[1][1]-bed[1])**2)
    (outer, _), (inner, _) = gates
    door = res.get('sw_door_hhead005', 2042)
    container = res.get('g_tresmilhig009', 2044)
    patient = res.get('body_invis001', 2044)
    lock, chest, body = fields(door), fields(container), fields(patient)
    name = localized(patient, body['locname'], tlk)

    treatment = res.get(body['conversation'], 2029)
    root = fields(treatment)
    # Match the inventory resource consumed by the successful treatment reply.
    item = fields(treatment, root['replylist'][4])['actionparamstrb'].lower()
    uti = res.get(item, 2025)
    medpac = fields(uti)
    count = sum(fields(container, i)['inventoryres'] == item for i in chest['itemlist'])
    quantity = count * medpac['stacksize']
    if not quantity or not lock['locked'] or not chest['locked']:
        raise ValueError('Unexpected 001EBO medical room templates')

    def line(dlg, node):
        return localized(dlg, fields(dlg, node)['text'], tlk)

    def opening(ref):
        dlg = res.get(ref, 2029)
        return line(dlg, fields(dlg)['entrylist'][0])

    def text(value, size):
        encoded = value.encode('ascii')
        if not encoded or len(encoded) >= size:
            raise ValueError(f'Invalid medical text: {value}')
        out.write(pack(f'<{size}s', encoded))

    out.write(pack('<5I4f', outer, inner, lock['openlockdc'], chest['openlockdc'], quantity, *storage, *bed))
    text(localized(door, lock['locname'], tlk), 40)
    text(localized(container, chest['locname'], tlk), 40)
    text(name, 40)
    text(localized(uti, medpac['localizedname'], tlk), 40)
    # Remove the PC action-bar instruction. The touch dialog offers Security directly.
    tutorial = opening(lock['conversation'])
    text(tutorial.rsplit('. ', 1)[0] + '.]', 256)
    # Vanilla's bin has no Conversation field value; TSLRCM attaches this DLG on close.
    text(opening(chest['conversation'] or 'got_meds'), 256)
    for index in (1, 2, 4, 5):  # Male critical, treatment offer, success, repeat visit.
        text(line(treatment, root['entrylist'][index]), 256)
    for index in (3, 2):
        text(line(treatment, root['replylist'][index]), 64)
