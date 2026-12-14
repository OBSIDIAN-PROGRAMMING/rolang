import sys
argv = sys.argv
target = ""
env = "staging"
force = False
if len(argv) > 2 and argv[1] == "push":
    target = argv[2]
i = 3
while i < len(argv):
    if argv[i] == "--force":
        force = True
    elif argv[i] == "--env" and i + 1 < len(argv):
        i += 1
        env = argv[i]
    elif argv[i].startswith("--env="):
        env = argv[i][6:]
    i += 1
print(f"{target} {env} {'true' if force else 'false'}")
