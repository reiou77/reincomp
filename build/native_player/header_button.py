"""Build the pinned Bunker header for both desktop players.

Unity runs Start and Update through the translated VM. The player calls the
header code after each original method and supplies a guest address for taps.
The generated C source finds the emblem beside it on Windows and uses the
pinned bunker_icon.h on Linux.
"""
from pathlib import Path
import sys


def adapted_source(mobile, name, changes, prefix='', suffix=''):
    source = (mobile/(name+'.c')).read_text(encoding='utf-8')
    for original_text, desktop_text in changes.items():
        if source.count(original_text) != 1:
            raise ValueError(f'The pinned Bunker {name} module changed')
        source = source.replace(original_text, desktop_text)
    return prefix + source + suffix


def header_source(mobile):
    # Bunker 1.17.3 needs the matching call into the backported controller_actions.c.
    backport = 'bunker_startup_header(' not in (mobile/'controller_actions.h').read_text(encoding='utf-8')
    if 'bunker_row_gap_keep(' in (mobile/'bunker_button.c').read_text(encoding='utf-8'):
        # Bunker 2.5: the row keeps the game's width, worked out from the row alone.
        row_fit = {
            'if (!seen->layout || seen->frames++ % 10) return;':
                'if (!seen->layout || seen->frames++ % 10 || !visible || !desktop_header_row_visible(seen->row)) return;',
            'void *count = call(m_child_count, seen->row, NULL);\n'
            '    int own = 0, n = count ? FIELD(count, 16, int) : 0;\n'
            '    for (int i = 0; i < n; i++) {\n'
            '        void *go = call(m_component_go, call(m_child, seen->row, (void *[]){&i}), NULL);\n'
            '        if (go != seen->copy) own += unboxed_bool(call(m_active_self, go, NULL));\n'
            '    }':
                'int own = desktop_header_buttons_shown(seen->row) - 1;  /* less the Bunker button, shown with the row */',
        }
    else:
        # Bunker 2.4 and older: the row fitted against the counters beside it.
        row_fit = {
            'corners(seen->row, row)': 'desktop_header_corners(seen->row, row)',
            'if (!seen->layout || seen->frames++ % 30) return;':
                'if (!seen->layout || seen->frames++ % 30 || !visible || !desktop_header_row_visible(seen->row)) return;',
            'if (!unboxed_bool(call(m_in_hierarchy, call(m_component_go, counter, NULL), NULL))) continue;\n'
            '        if (corners(call(m_component_tr, counter, NULL), box)) continue;':
                'if (desktop_header_counter_corners(counter, box)) continue;',
            'void *count = call(m_child_count, seen->row, NULL);\n'
            '    int shown = 0, n = count ? FIELD(count, 16, int) : 0;\n'
            '    for (int i = 0; i < n; i++)\n'
            '        shown += unboxed_bool(call(m_active_self, call(m_component_go, call(m_child, seen->row, (void *[]){&i}), NULL), NULL));':
                'int shown = desktop_header_buttons_shown(seen->row);',
            'components(seen->scope, k_counter)': 'desktop_header_counters(seen->scope, type_of(k_counter))',
        }
    return adapted_source(mobile, 'bunker_button', {
        # The desktop players handle controller input on the frame.
        '    bunker_pad_prepare(resolve);\n': '',
        '    bunker_pad_install();\n': '',
        'free(type);': 'il2cpp_free(type);',
        'FIELD(action, f_method_ptr, void *) = (void *)tap;':
            'FIELD(action, f_method_ptr, void *) = desktop_bunker_tap_address();',
        'start_original(self, method);': '(void)method;',
        'update_original(self, method);': '(void)method;' + ('\n    bunker_startup_header(self);' if backport else ''),
        'title_now_tick();': '/* polled by the desktop frame callback */',
        **row_fit,
        **({'    notice_dots_tick();\n': '', '    notice_dots_init(resolve, log);\n': ''}
           if 'notice_dots_tick();' in (mobile/'bunker_button.c').read_text(encoding='utf-8') else {}),
        'call(m_set_spacing, seen->layout, (void *[]){&want});':
            'call(m_set_spacing, seen->layout, (void *[]){&want});\n'
            '        desktop_refresh_header_layout(seen->row);',
        'pthread_t thread;\n    if (pthread_create(&thread, NULL, install, NULL)) return -1;\n    pthread_detach(thread);\n    return 0;':
            'return look_up();',
    },('extern void bunker_startup_header(void *);\n' if backport else '') +
       'extern void il2cpp_free(void *);\nextern void *desktop_bunker_tap_address(void);\n'
       'extern void desktop_refresh_header_layout(void *row);\n'
       'extern int desktop_header_corners(void *transform, float out[4]);\n'
       'extern int desktop_header_row_visible(void *row);\n'
       'extern int desktop_header_counter_corners(void *counter, float out[4]);\n'
       'extern int desktop_header_buttons_shown(void *row);\n'
       'extern void *desktop_header_counters(void *scope, void *type);\n',
       '\nvoid desktop_header_start(void *self){start_hook(self,m_start);}\n'
       'void desktop_header_update(void *self){update_hook(self,m_update);}\n'
       'void desktop_header_tap(void *self){tap(self,NULL);}\n')


if __name__ == '__main__':
    mobile, target = map(Path, sys.argv[1:])
    target.write_text(header_source(mobile), encoding='utf-8')
