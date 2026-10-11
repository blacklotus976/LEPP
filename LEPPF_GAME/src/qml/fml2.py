import sys
import time
import random
import msvcrt

WIDTH  = 80
HEIGHT = 30
FPS = 30

FIRE_CHARS  = " .:-=+*#%@"
SMOKE_CHARS = " .,:;irsXA253hMHGS#9B&@"

MAX_BUBBLES = 150

def clamp(v, lo, hi):
    return lo if v < lo else hi if v > hi else v

def get_key():
    if msvcrt.kbhit():
        return msvcrt.getch().decode(errors="ignore")
    return None

# ---------------- STATE ----------------

fire  = [[0.0]*WIDTH for _ in range(HEIGHT)]
smoke = [[0.0]*WIDTH for _ in range(HEIGHT)]
bubbles = []

fire_strength = 0.0
smoke_strength = 0.0
bubble_rate = 0.0

# Lightning state
lightning = [[" "] * WIDTH for _ in range(HEIGHT)]
lightning_active = False
lightning_state = "idle"  # idle / struck / fading

# ---------------- LIGHTNING ----------------

# def inject_lightning():
#     """Draw a unique lightning strike each frame while held."""
#     global lightning
#     lightning = [[" "] * WIDTH for _ in range(HEIGHT)]
#
#     # start from random horizontal top position (not always center)
#     x = WIDTH // 2 + random.randint(-5, 5)
#     y = 0
#
#     while y < HEIGHT:
#         lightning[y][x] = "|"  # main bolt
#
#         # branch left/right randomly
#         if random.random() < 0.2:
#             bx = clamp(x + random.choice([-1, 1]), 0, WIDTH-1)
#             lightning[y][bx] = "/" if bx < x else "\\"
#
#         # move downward
#         y += 1
#         x += random.randint(-1, 1)  # small horizontal drift
#         x = clamp(x, 0, WIDTH-1)

def inject_lightning():
    """Draw a jagged, realistic lightning with branches that randomly stop."""
    global lightning
    lightning = [[" "] * WIDTH for _ in range(HEIGHT)]

    trunk_x = WIDTH // 2 + random.randint(-2, 2)
    trunk_y = 0
    MAX_BRANCH_DEPTH = 2

    # Each tip: x, y, depth, remaining_life
    tips = [(trunk_x, trunk_y, 0, HEIGHT)]  # main trunk gets full life

    while tips:
        new_tips = []
        for x, y, depth, life in tips:
            if y >= HEIGHT or life <= 0:
                continue

            # choose symbol: mostly vertical
            if random.random() < 0.7:
                symbol = "|"
            else:
                symbol = random.choice(["/", "\\"])
            lightning[y][x] = symbol

            # main downward movement
            nx = clamp(x + (-1 if symbol == "/" else 1 if symbol == "\\" else 0), 0, WIDTH-1)
            ny = y + 1
            new_tips.append((nx, ny, depth, life-1))

            # branch occasionally, sparse
            if depth < MAX_BRANCH_DEPTH and random.random() < 0.15:
                branch_life = random.randint(2, HEIGHT // 3)  # branch length
                bx = clamp(x + random.choice([-1,1]), 0, WIDTH-1)
                by = y + 1
                new_tips.append((bx, by, depth+1, branch_life))

        tips = new_tips


def update_lightning():
    global lightning_state, lightning_active

    if lightning_active:
        # while held → full, random strike each frame
        lightning_state = "struck"
        inject_lightning()
    else:
        # key released → fade existing lightning quickly
        if lightning_state == "struck":
            lightning_state = "fading"
        if lightning_state == "fading":
            for y in range(HEIGHT):
                for x in range(WIDTH):
                    if lightning[y][x] != " " and random.random() < 0.6:
                        lightning[y][x] = " "
            # fully gone → idle
            if all(lightning[y][x] == " " for y in range(HEIGHT) for x in range(WIDTH)):
                lightning_state = "idle"

# ---------------- INJECTION ----------------

def inject_fire():
    for x in range(WIDTH):
        if random.random() < 0.6 * fire_strength:
            fire[HEIGHT-1][x] = max(fire[HEIGHT-1][x], random.uniform(6,9) * fire_strength)

def inject_smoke():
    for x in range(WIDTH):
        if random.random() < 0.4 * smoke_strength:
            smoke[HEIGHT-1][x] = max(smoke[HEIGHT-1][x], random.uniform(4,7) * smoke_strength)

def inject_bubbles():
    if len(bubbles) >= MAX_BUBBLES:
        return
    count = random.randint(1, int(3 + bubble_rate * 5))
    for _ in range(count):
        bubbles.append({
            "x": random.uniform(0, WIDTH-1),
            "y": HEIGHT-2,
            "vx": random.uniform(-0.2, 0.2),
            "vy": random.uniform(-0.5, -1.2),
            "size": random.choice([1,2]),
            "life": random.randint(15, 40)
        })

# ---------------- UPDATE ----------------

def update_fire():
    for y in range(HEIGHT-1):
        for x in range(WIDTH):
            src = clamp(x + random.randint(-1,1), 0, WIDTH-1)
            cooling = random.uniform(0.2, 0.8)
            fire[y][x] = max(fire[y+1][src] - cooling, 0)
    if fire_strength < 0.05:
        for x in range(WIDTH):
            fire[HEIGHT-1][x] *= 0.5

def update_smoke():
    for y in range(HEIGHT-1):
        for x in range(WIDTH):
            src = clamp(x + random.randint(-1,1), 0, WIDTH-1)
            fade = random.uniform(0.05, 0.15)
            smoke[y][x] = max(smoke[y+1][src] - fade, 0)
    if smoke_strength < 0.05:
        for x in range(WIDTH):
            smoke[HEIGHT-1][x] *= 0.5

def update_bubbles():
    global bubbles
    new = []
    for b in bubbles:
        b["x"] += b["vx"]
        b["y"] += b["vy"]
        b["vx"] += random.uniform(-0.05, 0.05)
        b["life"] -= 1
        if b["life"] > 0 and b["y"] > 0:
            if random.random() < 0.03:
                continue
            new.append(b)
    bubbles = new

# ---------------- RENDER ----------------

def render():
    grid = [[" "] * WIDTH for _ in range(HEIGHT)]

    for y in range(HEIGHT):
        for x in range(WIDTH):
            v = smoke[y][x]
            if v > 0:
                idx = clamp(int(v), 0, len(SMOKE_CHARS)-1)
                grid[y][x] = SMOKE_CHARS[idx]

    for y in range(HEIGHT):
        for x in range(WIDTH):
            v = fire[y][x]
            if v > 0:
                idx = clamp(int(v), 0, len(FIRE_CHARS)-1)
                grid[y][x] = FIRE_CHARS[idx]

    for b in bubbles:
        x = int(b["x"])
        y = int(b["y"])
        if 0 <= x < WIDTH and 0 <= y < HEIGHT:
            grid[y][x] = "o" if b["size"] == 1 else "O"

    for y in range(HEIGHT):
        for x in range(WIDTH):
            if lightning[y][x] != " ":
                grid[y][x] = lightning[y][x]

    sys.stdout.write("\x1b[H")
    for row in grid:
        sys.stdout.write("".join(row) + "\n")
    sys.stdout.flush()

# ---------------- MAIN ----------------

def main():
    global fire_strength, smoke_strength, bubble_rate, lightning_active

    active = None
    last_input = 0

    sys.stdout.write("\x1b[2J\x1b[H\x1b[?25l")
    sys.stdout.flush()

    try:
        while True:
            key = get_key()
            now = time.time()

            if key:
                active = key
                last_input = now

            if now - last_input > 0.15:
                active = None

            if active == 'q':
                break

            # Strength ramp / fade
            fire_strength = min(fire_strength + 0.15, 1.0) if active == 'f' else fire_strength * 0.3
            smoke_strength = min(smoke_strength + 0.1, 1.0) if active == 's' else smoke_strength * 0.4
            bubble_rate = min(bubble_rate + 0.15, 1.0) if active == 'b' else bubble_rate * 0.5
            lightning_active = True if active == 'l' else False

            # Injection
            if fire_strength > 0.05: inject_fire()
            if smoke_strength > 0.05: inject_smoke()
            if bubble_rate > 0.05: inject_bubbles()

            # Update all
            update_fire()
            update_smoke()
            update_bubbles()
            update_lightning()

            render()
            time.sleep(1/FPS)

    finally:
        sys.stdout.write("\x1b[?25h")

if __name__ == "__main__":
    main()