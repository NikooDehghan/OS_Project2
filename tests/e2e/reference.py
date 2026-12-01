
import math


def detect_outliers(values):
    n = len(values)
    mask = [0] * n

    if n < 50:
        return mask

    ordered = sorted(values)

    lower_index = (n - 1) // 50
    upper_index = (49 * (n - 1) + 49) // 50

    lower = ordered[lower_index]
    upper = ordered[upper_index]

    for i, value in enumerate(values):
        if value < lower or value > upper:
            mask[i] = 1

    return mask


def normalize(values):
    minimum = min(values)
    maximum = max(values)

    if maximum == minimum:
        return [0.0] * len(values)

    return [
        (value - minimum) / (maximum - minimum)
        for value in values
    ]


def replace_outliers(values, mask):
    result = values.copy()
    n = len(values)

    for i in range(n):
        if mask[i] == 0:
            continue

        left = next(
            (j for j in range(i - 1, -1, -1)
             if mask[j] == 0),
            None
        )

        right = next(
            (j for j in range(i + 1, n)
             if mask[j] == 0),
            None
        )

        if left is not None and right is not None:
            result[i] = (values[left] + values[right]) / 2.0
        elif left is not None:
            result[i] = values[left]
        elif right is not None:
            result[i] = values[right]
        else:
            result[i] = 0.0

    return result


def process_row(values, window_size):
    mask = detect_outliers(values)

    normalized = normalize(values)

    chunk_count = len(values) // window_size

    chunks = []

    for chunk_id in range(chunk_count):
        start = chunk_id * window_size
        end = start + window_size

        chunk_values = normalized[start:end]
        chunk_mask = mask[start:end]

        result = replace_outliers(chunk_values, chunk_mask)

        chunks.append(result)

    return chunks


def reference(input_path, window_size):
    expected = []

    with open(input_path, "r", encoding="ascii") as file:
        for line in file:
            tokens = line.split()

            if not tokens:
                continue

            values = [float(token) for token in tokens]

            if not all(math.isfinite(x) for x in values):
                raise ValueError("Non-finite input")

            expected.append(
                process_row(values, window_size)
            )

    return expected
