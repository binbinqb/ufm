"""Kvaser peer for the isolated NM probe. Caller supplies live buses and capture."""
import can


def check_peer(buses, collect, frames):
    def send(node=0x11, cbv=0, length=8):
        data = bytes([node, cbv]) + bytes(length - 2)
        buses[0].send(can.Message(arbitration_id=0x511, is_extended_id=False,
                                 data=data), timeout=0.1)

    def window(name, seconds, expected):
        collect(name, seconds)
        rows = [(t, data) for phase, ch, t, ident, data, _, _ in frames
                if phase == name and ch == 0 and ident == 0x510]
        assert len(rows) == expected, (name, rows)
        assert all(data == "1000000000000000" for _, data in rows)
        for first, second in zip(rows, rows[1:]):
            assert 0.085 < second[0] - first[0] < 0.115, rows

    # Start only after the boot request and both sleep windows have elapsed.
    send(length=7)
    send(node=0x10)
    window("invalid", 0.25, 0)
    send()
    window("passive", 0.65, 4)
    send()
    window("ready", 0.90, 0)
    # Without the previous renewal this frame would trigger a new burst.
    send()
    window("renewed", 0.20, 0)
    send(cbv=1)
    window("repeat", 0.65, 4)
    window("quiet", 1.35, 0)
    assert not any(error or ext for _, _, _, _, _, error, ext in frames)
    for ch, ids in enumerate(({0x180, 0x182}, {0x280, 0x281, 0x282})):
        observed = {ident for phase, i, _, ident, *_ in frames if i == ch and phase == "quiet"}
        assert ids <= observed, observed
    assert not any(ch == 1 and ident == 0x510 for _, ch, _, ident, *_ in frames)
