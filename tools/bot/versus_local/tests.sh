#!/bin/bash
# the list required before a push, then what this branch changed
cd /home/user/ie-recomp/tools
/tmp/ie-work/slot.sh python3 -m unittest tests.test_shutdown_signals tests.test_ui_glossary tests.test_ui_lang tests.test_ci_and_docs tests.test_gpu2d_audio tests.test_gpu3d_native tests.test_check_kit_compile tests.test_ui_polish tests.test_ui_icons tests.test_control_words tests.test_button_play tests.test_wireless tests.test_ie1_regions tests.test_port_names > /tmp/ie-work/versus-ie1/tests.log 2>&1
echo "exit $?" >> /tmp/ie-work/versus-ie1/tests.log
