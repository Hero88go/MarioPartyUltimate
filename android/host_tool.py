# Runs the PC's own copy of a tool the Android build made for the phone: host_tool.py <the PC build's folder> <tool> <arguments>
import os, subprocess, sys
folder, tool = sys.argv[1], os.path.basename(sys.argv[2])
sys.exit(subprocess.call([os.path.join(folder, tool + '.exe')] + sys.argv[3:]))
