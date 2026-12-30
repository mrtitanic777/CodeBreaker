CodeBreaker turns compiled programs back into source code, then runs both to check it.

Windows   Open CodeBreaker.exe. It runs in 64-bit or 32-bit mode, whichever this computer needs (Windows XP and later).
          To type commands, use CodeBreaker.com:  CodeBreaker.com decompile FILE
          To carry it on a USB stick, copy everything in this folder to the stick.
Linux     Run install.sh, or bin/codebreaker with a command.

Guide:        https://github.com/mrtitanic777/CodeBreaker
Source code:  https://github.com/mrtitanic777/CodeBreaker/releases  ("Source code" of the same version, with the complete source of
              the third-party parts: Open Watcom's compilers and linker, and Unicorn)

The C++ files under config, subsystems and thirdparty are not CodeBreaker's own source: they are the parts that are compiled into the
programs it converts. LICENSE and NOTICE say what everything is licensed under.
