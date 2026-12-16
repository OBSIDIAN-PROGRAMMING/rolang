import csv
tot = 0; usum = 0; rows = 0
with open("/tmp/importrace_data.csv", newline="") as f:
    rd = csv.reader(f)
    next(rd)
    for p in rd:
        if len(p) < 3: continue
        usum += int(p[1]); tot += int(p[2]); rows += 1
avg = usum / rows if rows else 0.0
print(f"rows={rows} total={tot} avg2={avg:.2f}")
