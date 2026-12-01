"""Turn spoken date phrases ("next Tuesday", "the fifth", "end of the month") into real dates.

Small language models are bad at calendar arithmetic, so the model only copies the words that
were said and this deterministic code does the math. This file is the reference version that
gets ported to C++ for the app.
"""
from __future__ import annotations

import re
from datetime import date, timedelta

WEEKDAYS = ["monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday"]
MONTHS = ["january", "february", "march", "april", "may", "june", "july", "august", "september",
          "october", "november", "december"]
ORDINAL_WORDS = {
    "first": 1, "second": 2, "third": 3, "fourth": 4, "fifth": 5, "sixth": 6, "seventh": 7, "eighth": 8,
    "ninth": 9, "tenth": 10, "eleventh": 11, "twelfth": 12, "thirteenth": 13, "fourteenth": 14,
    "fifteenth": 15, "sixteenth": 16, "seventeenth": 17, "eighteenth": 18, "nineteenth": 19, "twentieth": 20,
    "twenty first": 21, "twenty second": 22, "twenty third": 23, "twenty fourth": 24, "twenty fifth": 25,
    "twenty sixth": 26, "twenty seventh": 27, "twenty eighth": 28, "twenty ninth": 29, "thirtieth": 30,
    "thirty first": 31,
}
NUMBER_WORDS = {"a": 1, "one": 1, "two": 2, "three": 3, "four": 4, "five": 5, "six": 6, "seven": 7, "ten": 10,
                "couple": 2, "few": 3}


def _month_end(d: date) -> date:
    nxt = date(d.year + (d.month == 12), d.month % 12 + 1, 1)
    return nxt - timedelta(days=1)


def _next_day_of_month(today: date, day: int) -> date | None:
    """Next date with this day number, today counts (said on the 26th, 'the fifth' = next month's 5th)."""
    y, m = today.year, today.month
    for _ in range(13):
        try:
            d = date(y, m, day)
            if d >= today:
                return d
        except ValueError:
            pass
        y, m = (y + 1, 1) if m == 12 else (y, m + 1)
    return None


def resolve(phrase: str | None, today: date) -> date | None:
    if not phrase:
        return None
    p = re.sub(r"[^\w\s]", " ", phrase.lower().replace("-", " "))
    p = re.sub(r"\s+", " ", p).strip()

    if re.search(r"\b(today|tonight|this (morning|afternoon|evening)|rn|right now|asap)\b", p):
        return today
    if re.search(r"\b(tomorrow|tmrw|tmr)\b", p):
        return today + timedelta(days=1)
    if "day after tomorrow" in p:
        return today + timedelta(days=2)
    if re.search(r"\bend of (the )?(this )?week\b", p):
        return today + timedelta(days=(4 - today.weekday()) % 7)  # Friday
    if re.search(r"\bend of (the )?(this )?month\b", p):
        return _month_end(today)
    if re.search(r"\bend of next month\b", p):
        return _month_end(_month_end(today) + timedelta(days=1))

    m = re.search(r"\bin (a|one|two|three|four|five|six|seven|ten|couple|few|\d+)( of)? (day|week)s?\b", p)
    if m:
        n = NUMBER_WORDS.get(m.group(1)) or int(m.group(1))
        return today + timedelta(days=n * (7 if m.group(3) == "week" else 1))

    # month + day: "december 5", "dec 5th", "5th of december"
    for i, name in enumerate(MONTHS, 1):
        for mon in (name, name[:3]):
            m = re.search(rf"\b{mon}\b (\d{{1,2}})(st|nd|rd|th)?\b", p) or \
                re.search(rf"\b(\d{{1,2}})(st|nd|rd|th)? of {mon}\b", p)
            if m:
                d = date(today.year, i, int(m.group(1)))
                return d if d >= today else date(today.year + 1, i, int(m.group(1)))

    # weekday: "friday", "next tuesday", "before wednesday", "this thursday"
    for i, wd in enumerate(WEEKDAYS):
        if re.search(rf"\b{wd}s?\b", p):
            ahead = (i - today.weekday()) % 7 or 7  # same weekday = next week's
            if re.search(rf"\bnext week {wd}\b|\b{wd} next week\b", p):
                ahead += 7 if ahead < 7 else 0
            return today + timedelta(days=ahead)

    # day of month: "the fifth", "the 23rd", "on the twenty third"
    for word, n in sorted(ORDINAL_WORDS.items(), key=lambda kv: -len(kv[0])):
        if re.search(rf"\b{word}\b", p):
            return _next_day_of_month(today, n)
    m = re.search(r"\b(\d{1,2})(st|nd|rd|th)\b", p)
    if m:
        return _next_day_of_month(today, int(m.group(1)))
    return None


if __name__ == "__main__":
    t = date(2026, 11, 26)  # Thursday
    for s, want in [("by Friday", "2026-11-27"), ("tomorrow morning", "2026-11-27"), ("on the fifth", "2026-12-05"),
                    ("Thursday", "2026-12-03"), ("Monday at ten thirty", "2026-11-30"),
                    ("end of the month", "2026-11-30"), ("before Wednesday", "2026-12-02"),
                    ("by next Tuesday", "2026-12-01"), ("the twenty-third", "2026-12-23"),
                    ("Dec 5th", "2026-12-05"), ("in two weeks", "2026-12-10"), ("that Friday afternoon", "2026-11-27"),
                    ("next week", None), (None, None)]:
        got = resolve(s, t)
        ok = (str(got) if got else None) == want
        print(f"{'ok ' if ok else 'BAD'} {s!s:28} -> {got}")
