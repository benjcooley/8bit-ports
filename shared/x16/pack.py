"""Block compression for the 65C02 loader in unpack.inc."""

# Each block expands into $0a00..$9eff before being moved to its destination.
PAYLOAD_LIMIT = 0x9f00 - 0x0a00


def distance_width(distance):
    if distance <= 32:
        return 5
    if distance <= 256:
        return 8
    return 11 if distance <= 2048 else 16


def pack(data):
    """Choose the least costly LZ tokens at each byte, working backwards.

    Each literal costs nine bits. A copy uses a flag, two distance selector
    bits, distance minus one and an interleaved gamma code for length minus
    one. The loader supports 2..256 bytes per copy, including overlapping
    forward copies, so a run of equal bytes can use distance one.
    """
    n = len(data)
    if n > PAYLOAD_LIMIT:
        raise ValueError("Unpacked block exceeds the fixed RAM window")
    cost = [0] * (n + 1)
    choices = [(0, 1)] * n
    for pos in range(n - 1, -1, -1):
        cost[pos] = 9 + cost[pos + 1]
        limit = min(n - pos, 256)
        longest = 1
        while longest < limit:
            # Find the closest match that improves on the previous length.
            # Exclude the current starting byte but allow overlap at the end.
            length = longest + 1
            source = data.rfind(data[pos:pos+length], 0, pos+length-1)
            if source < 0:
                break
            distance = pos - source
            while length < limit and data[pos+length] == data[source+length]:
                length += 1

            # Within each equal-price gamma range only the longest match
            # can win. Dropping the first byte of an encoded suffix never
            # increases its price (the cheapest two-byte copy costs 9 bits).
            width = distance_width(distance)
            size = length
            while size > longest:
                power = (size - 1).bit_length() - 1
                price = 4 + width + 2 * power + cost[pos + size]
                if price < cost[pos]:
                    cost[pos] = price
                    choices[pos] = distance, size
                size = 1 << power
            longest = length

    # Insert each fresh control byte immediately before its first bit is
    # needed. The loader can then read whole literal and offset bytes intact.
    stream = bytearray()
    slot = mask = 0

    def bits(value, count):
        nonlocal slot, mask
        for shift in reversed(range(count)):
            if not mask:
                slot = len(stream)
                stream.append(0)
                mask = 128
            if value >> shift & 1:
                stream[slot] |= mask
            mask >>= 1

    pos = 0
    while pos < n:
        distance, length = choices[pos]
        delta = distance - 1
        if not distance:
            bits(0, 1)
            stream.append(data[pos])
        else:
            width = distance_width(distance)
            if width == 5:
                bits(0b100, 3)
                bits(delta, 5)
            elif width == 8:
                bits(0b101, 3)
                stream.append(delta)
            elif width == 11:
                bits(0b110, 3)
                bits(delta >> 8, 3)
                stream.append(delta & 255)
            else:
                bits(0b111, 3)
                stream.extend(delta.to_bytes(2, "big"))
            code = length - 1
            for shift in reversed(range(code.bit_length() - 1)):
                bits((code >> shift) & 1, 2)  # zero then one more data bit
            bits(1, 1)
        pos += length
    bits(0b111, 3)
    stream.append(255)  # impossible high byte of a distance in fixed RAM
    return stream
