# QB_Nebulae_V2

-- Credentials -- 

ssh alarm@192.168.12.1
passw: alarm

sudo passw: root

--  Instruction to do life changes on RPI -- 

Nebulae is C++ (Code/nebulae/src/) and is compiled on the Pi:

1. Edit the file, e.g. nano /home/alarm/QB_Nebulae_V2/Code/nebulae/src/ui.cpp. You can do it as alarm, who owns the folder.
2. Restart Nebulae:
sudo systemctl restart nebulae
startup.sh runs build_nebulae.sh, which rebuilds when a .h, .cpp or CMake file has changed (the button LEDs show the progress). nebio (Code/nebio/src/) is rebuilt the same way.
3. Watch the log for mistakes (a compile error or a crash shows up here):
journalctl -u nebulae -f

Good to know:
- SuperCollider classes (NebInterface.sc in /usr/share/SuperCollider/Extensions/): those need sudo systemctl restart sclang.
- A firmware update replaces the whole folder, so changes you made on the Pi are lost at the next update. Copy them back into the repo (or tell me, and I'll fetch them from the Pi) before you build the next firmware.

-- To see heat in rpi (I dont want to install not needed packages) -- 
cat /sys/class/thermal/thermal_zone0/temp | sed 's/\(..\)\(...\)/\1.\2°C/'

-- Alter the usb stick instr so it can be reloaded ---

sudo mkdir -p /tmp/stick && sudo mount /dev/sda1 /tmp/stick
sudo nano /tmp/stick/2_wave_tables.scd   # make your changes and save
sudo umount /tmp/stick

If in quite mode one need to start usb:
sudo bash /home/alarm/QB_Nebulae_V2/Code/scripts/usb_power.sh on && sudo mount /dev/sda1 /tmp/stick

--See buffer under run in jack
sudo journalctl -u 'jack@*' -f -n 0 | grep --line-buffered XRun
#Count xruns in the last 10 minutes:
sudo journalctl -u 'jack@*' --since "10 min ago" | grep -c XRun
--

---- To build the Instrument tester ---

From the repository's folder, in the "MSYS2 UCRT64" terminal (Windows) or any shell (Linux, macOS):

bash InstrumentTester/build.sh

It builds into InstrumentTester/build and prints where the program is (see InstrumentTester/README.md).
The first build also downloads JUCE and takes a few minutes. After that, only the changed files are compiled.

From PowerShell, in the repository's folder:

$env:MSYSTEM='UCRT64'; $env:CHERE_INVOKING='1'
& 'D:\msys64\usr\bin\bash.exe' -l InstrumentTester/build.sh

Close the tester before you build. Windows locks a running .exe, so the link step fails while it's open.

To run MSYS2:
Press Win + R, type D:\msys64\ucrt64.exe