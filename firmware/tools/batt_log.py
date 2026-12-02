"""`yay battery log dump`'s lines read back (固件总策划 11-26): the bench's discharge log copied off the TF card over the
USB console, without the USB disk (that wants the Mac unlocked, and nobody sits by the bench).

The device prints, the file's length fixed as the dump begins (a log still writing is sent up to there):
    BATTLOG_BEGIN n=<lines> bytes=<bytes>
    BL <seq> <the file's line>          (seq from 0)
    BATTLOG_END
or, with no card or no file, `BATTLOG_ERROR <why>` alone. Another task's log line may come in between, or break one of
ours: those are not ours (no "BL " at its start, or a seq out of order) and count as missing. Pure: no serial port here (yay_dev.py batt-log reads it; test_batt_log.py).
"""


def parse(lines):
    """The console's lines (str, without newlines) -> dict: ok, rows (the file's lines in order), n and bytes as the
    device said them, missing (the seqs not received), problems (why not ok, for the person running it)."""
    begun = ended = False
    n = size = None
    rows, got = {}, set()
    problems = []
    for line in lines:
        if line.startswith('BATTLOG_ERROR'):
            return {'ok': False, 'rows': [], 'n': None, 'bytes': None, 'missing': [],
                    'problems': ['the device: ' + line[len('BATTLOG_ERROR'):].strip()]}
        if not begun:
            if line.startswith('BATTLOG_BEGIN'):
                begun = True
                for part in line.split()[1:]:
                    key, _, value = part.partition('=')
                    if key == 'n' and value.isdigit():
                        n = int(value)
                    elif key == 'bytes' and value.isdigit():
                        size = int(value)
            continue
        if line.startswith('BATTLOG_END'):
            ended = True
            break
        if not line.startswith('BL '):
            continue  # another task's line between ours
        seq, _, text = line[3:].partition(' ')
        if not seq.isdigit() or int(seq) in got:
            continue
        rows[int(seq)] = text
        got.add(int(seq))
    if not begun:
        problems.append('no BATTLOG_BEGIN')
    elif n is None or size is None:
        problems.append('BATTLOG_BEGIN without n= and bytes=')
    if begun and not ended:
        problems.append('no BATTLOG_END')
    missing = [s for s in range(n)] if n else []
    missing = [s for s in missing if s not in got]
    if missing:
        problems.append('%d lines missing (seq %s%s)' % (len(missing), ', '.join(map(str, missing[:10])),
                                                         ', ...' if len(missing) > 10 else ''))
    extra = [s for s in got if n is not None and s >= n]
    if extra:
        problems.append('%d lines past n=%d' % (len(extra), n))
    ordered = [rows[s] for s in sorted(rows)]
    if not missing and n is not None and size is not None:
        sent = sum(len(r.encode('utf-8')) + 1 for r in ordered)  # each line and its newline
        if len(ordered) != n:
            problems.append('%d lines, the device said %d' % (len(ordered), n))
        elif sent != size and sent - 1 != size:  # the file's last line may have no newline
            problems.append('%d bytes, the device said %d' % (sent, size))
    return {'ok': not problems, 'rows': ordered, 'n': n, 'bytes': size, 'missing': missing, 'problems': problems}
