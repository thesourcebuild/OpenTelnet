# Test cases

Every case OpenTelnet's tests run, with the RFC section or rule it checks. The C library
and the Python twin run the same cases under the same names:

- **Vectors** (`tests/vectors/*.json`): byte-level cases written once as data, run by
  `tests/test_otelnet_vectors.c` (through `tests/gen_vectors.py`) and
  `tests/test_otelnet_vectors.py`.
- **Procedural cases** (`tests/test_otelnet_core.c` and `.py`): failures injected, the
  handler's rules, `read_into`, registration, the names and random streams.
- **Port cases** (`tests/test_otelnet_socket.c`, `tests/test_port_cpython.py`,
  `tests/test_port_mp.py`): the socket, CPython and MicroPython ports over loopback, in one
  process, with OpenTelnet's server and client roles at the two ends. The embedded ports
  (Pico W, ESP-IDF, Arduino) are build-checked through the examples and checked on the
  boards.
- **Tool cases** (`tests/test_otelnet_trace.c`): `otelnet_proxy`'s decoder, C alone.
- **The fuzz target** (`tests/fuzz/fuzz_decoder.c`, C alone): any stream through a
  connection with every option, each role and reading mode, an acting handler and failing
  sends; it aborts on a broken bound (the buffers, the parser's state, the output gathered
  between calls), on a decoder that stops making progress, and on a call the handler or an
  ended connection should have refused. `test_otelnet_fuzz` replays the vectors' streams
  (`tests/fuzz/gen_seeds.py`) and 3000 fixed random inputs through it on every build; the
  `fuzz` preset fuzzes it with libFuzzer, and the `sanitize` and `fuzz` presets run all of
  this under AddressSanitizer and UndefinedBehaviorSanitizer.
- **Repository checks** (`tests/test_tables.py`, `tests/test_repository.py`): the C and
  Python tables agree entry by entry, the stubs match their modules, the versions agree,
  the C has no static mutable data, the build files list every source and public header,
  and this file lists every case.

`tests/test_repository.py` fails when a case is missing here.

## Vectors: `client.json`

| Case | Source |
| --- | --- |
| `client_offer_and_policies` | RFC 854, RFC 857, RFC 858, RFC 1143 |
| `client_naws_sent_when_on` | RFC 1073 |
| `client_answers_the_server_first` | RFC 1143 |
| `client_keys_in_binary` | RFC 854 page 11, RFC 856 |
| `status_empty_is` | RFC 859 |

## Vectors: `comport.json`

| Case | Source |
| --- | --- |
| `comport_access_server` | RFC 2217 sections 1 to 5 |
| `comport_client` | RFC 2217 sections 1 to 5 |
| `comport_without_binary` | RFC 2217, RFC 856 |

## Vectors: `core.json`

| Case | Source |
| --- | --- |
| `answers_to_its_requests_are_not_acknowledged` | RFC 1143 section 7 |
| `option_change_is_confirmed_once` | RFC 1143 section 7 |
| `refusal_of_its_request_is_not_acknowledged` | RFC 1143 section 7 |
| `other_options_stay_disabled` | RFC 854 page 3, RFC 1143 |
| `chosen_changes` | RFC 858, RFC 859, RFC 860 |
| `status_send_is_answered` | RFC 859 |
| `q_method_requests_and_queue` | RFC 1143 section 7 |
| `q_method_errors_warn` | RFC 1143 section 7 |
| `requests_need_a_registered_option` | RFC 1143 |
| `data_bytes` | RFC 854 page 11 |
| `editing_commands_default` | RFC 854 page 13 |
| `editing_commands_mapped` | RFC 854 page 13 |
| `ayt_without_answer_is_an_event` | RFC 854 page 13 |
| `ayt_flood_gets_one_answer` | RFC 854 page 13 |
| `ayt_answer_is_sent_as_data` | RFC 854 pages 11 and 13 |
| `unterminated_subnegotiation_is_given_up` | OpenTelnet: an unterminated block is given up past give_up |
| `subnegotiation_too_long_is_dropped` | B3 subnegotiation size |
| `command_inside_subnegotiation_ends_it` | RFC 855; OpenTelnet: IAC and a command end an unterminated block |
| `request_inside_subnegotiation_ends_it` | RFC 855; OpenTelnet: IAC and a command end an unterminated block |
| `sequences_split_across_reads` | RFC 854 |
| `binary_keeps_nul` | RFC 856 |
| `unknown_command_and_stray_se` | RFC 854 |
| `commands_are_events` | RFC 854, RFC 1184 |
| `eor_only_while_on` | RFC 885 |
| `timing_mark` | RFC 860 |
| `timing_mark_unregistered` | RFC 860 |
| `naws_reports` | RFC 1073 |
| `two_resizes_are_two_events` | RFC 1073 |
| `subnegotiation_for_unregistered_option` | RFC 855 |
| `status_is_received` | RFC 859 |
| `status_flood_gets_one_is` | RFC 859 |
| `own_option_raw_events` | RFC 855 |
| `output_escapes_iac` | RFC 854 |
| `bare_cr_is_sent_as_cr_nul` | RFC 854 page 11 |
| `binary_output_is_not_mapped` | RFC 856 |
| `text_output_ends_lines_with_cr_lf` | RFC 854 page 11: write_text()'s LF as CR LF, CR NUL kept |
| `text_output_in_binary` | RFC 856: write_text()'s LF as CR LF with our BINARY on too |
| `text_input_reads_each_end_of_line_as_lf` | RFC 854 page 11: set_text_input(), CR LF, CR NUL, a CR and a LF alone each one LF |
| `text_input_gives_an_end_of_line_at_once` | RFC 854 page 11: a CR read as LF when it comes, its LF dropped in a later receive and after a command, NUL dropped; turned off, bytes again |
| `text_input_with_binary` | RFC 856: with the peer's BINARY on, the same ends of line, NUL dropped, 8-bit text kept |
| `send_command_refusals` | RFC 854, RFC 858 |
| `protocol_replies_are_flushed` | OpenTelnet: every automatic reply is flushed |
| `sb_while_asked_off_ignores_an_asked_side` | RFC 1143 section 7: by default a block needs the side on |
| `sb_while_asked_takes_an_asked_side` | BSD telnet's suboption(): with otelnet_set_sb_while_asked(), a side asked for takes a block; the Q state stays WANTYES |
| `sb_while_asked_not_while_turning_off` | RFC 1143 section 7: WANTYES with the opposite queued, and WANTNO, still don't |
| `sb_while_asked_own_option` | RFC 855: an own option's block is raised while a side is asked for |

## Vectors: `linemode.json`

| Case | Source |
| --- | --- |
| `linemode_server_rfc1184_example` | RFC 1184 sections 2, 5.5 and 5.10 |
| `linemode_client_exports_and_follows` | RFC 1184 sections 2, 5.2, 5.5 and 5.8 |
| `linemode_server_without_characters` | RFC 1184 sections 5.5 and 5.9 |
| `linemode_server_with_characters` | RFC 1184 sections 5.5 and 5.9 |
| `linemode_crossing_changes_settle_on_the_clients` | RFC 1184 section 5.5, rule 2 |
| `linemode_forwardmask_sizes` | RFC 1184 sections 2.3 and 5.6 |
| `sb_while_asked_off_linemode_waits_for_do` | RFC 1143 section 7, RFC 1184 section 2: by default the client opens on DO |
| `sb_while_asked_linemode_opens_once` | BSD telnet's suboption(), RFC 1184 sections 2.2 and 5.5: the first block starts the side, the late DO doesn't again |

## Vectors: `mud.json`

| Case | Source |
| --- | --- |
| `mssp_server_sends_its_table` | MSSP (tintin.mudhalla.net/protocols/mssp): the table on DO, an array as one MSSP_VAR |
| `mssp_empty_table_sends_nothing` | MSSP (tintin.mudhalla.net/protocols/mssp) |
| `mssp_crawler_reads_the_table` | MSSP (tintin.mudhalla.net/protocols/mssp): a value per event, an array's name repeated, a name alone skipped |
| `mssp_malformed_tables` | MSSP (tintin.mudhalla.net/protocols/mssp) |
| `mssp_table_comes_from_the_server` | MSSP (tintin.mudhalla.net/protocols/mssp): only the server sends one |
| `gmcp_messages_both_ways` | GMCP (tintin.mudhalla.net/protocols/gmcp): Package.Message, a space, the data |
| `gmcp_client_side` | GMCP (tintin.mudhalla.net/protocols/gmcp): the client, after the server's WILL |
| `gmcp_refusals` | GMCP (tintin.mudhalla.net/protocols/gmcp) |
| `zmp_commands_both_ways` | ZMP (zmp.sourcemud.org): NUL-terminated strings, the command first |
| `zmp_refusals` | ZMP (zmp.sourcemud.org) |

## Vectors: `options.json`

| Case | Source |
| --- | --- |
| `ttype_server_asks_for_names` | RFC 1091 sections 5 and 8 |
| `ttype_client_cycles_its_list` | RFC 1091 sections 6 and 8 |
| `ttype_empty_list_answers_unknown` | RFC 1091 section 6 |
| `ttype_name_with_iac_is_doubled` | RFC 854 page 14 |
| `ttype_direction_and_malformed` | RFC 1091 section 5 |
| `tspeed_server_reads_speeds` | RFC 1079 section 4 |
| `tspeed_client_answers` | RFC 1079 section 4 |
| `xdisploc_server_reads_display` | RFC 1096 section 4 |
| `xdisploc_client_answers` | RFC 1096 section 4 |
| `lflow_server_restart_any` | RFC 1372 section 5 |
| `lflow_server_restart_xon` | RFC 1372 section 5 |
| `lflow_client_events` | RFC 1372 sections 2 and 5 |
| `new_environ_server_reads_variables` | RFC 1572 sections 2 and 6 |
| `new_environ_client_answers_send` | RFC 1572 sections 2 and 6 |
| `old_environ_only_without_new_environ` | RFC 1572 section 6, RFC 1571 |
| `old_environ_client_follows_a_swapped_server` | RFC 1571 sections 2 and 4 |
| `old_environ_client_with_a_correct_server` | RFC 1408, RFC 1571 section 4 |
| `old_environ_server_correct_client` | RFC 1571 sections 3 and 5 |
| `old_environ_server_swapped_by_counts` | RFC 1571 sections 3 and 5 |
| `old_environ_server_swapped_by_names` | RFC 1571 sections 3 and 5 |
| `old_environ_server_swapped_by_empty_var` | RFC 1571 sections 3 and 5 |
| `old_environ_server_swapped_by_first_value` | RFC 1571 sections 3 and 5 |
| `charset_request_is_answered` | RFC 2066 section 2 |
| `charset_our_request_and_its_answers` | RFC 2066 section 2 |
| `charset_crossing_requests_server` | RFC 2066 section 2 |
| `charset_crossing_requests_client` | RFC 2066 section 2 |
| `sb_while_asked_off_ttype_send_ignored` | RFC 1143 section 7, RFC 1091 section 6: by default a SEND needs our side on |
| `sb_while_asked_ttype_keeps_its_place` | BSD telnet's suboption(), RFC 1091 section 6: the late DO doesn't restart the list |
| `sb_while_asked_refused_side_starts_over` | RFC 1091 section 6: a refused side is told off, so the next asks start the list again |
| `sb_while_asked_off_new_environ_send_ignored` | RFC 1143 section 7, RFC 1572 section 3: by default a SEND needs our side on |
| `sb_while_asked_new_environ_send_answered` | BSD telnet's suboption(), RFC 1572 section 3: telnetlib3's SEND without DO is answered; INFO still needs our side on |

## Procedural cases: `test_otelnet_core`

| Case | Checks |
| --- | --- |
| `offer_send_failure_leaves_nothing_pending` | RFC 1143: a failed offer leaves nothing pending |
| `give_up_default_and_floor` | B3: give_up defaults to 1024 and is never below the buffer |
| `full_buffer_is_decoded` | B3: a full receive buffer and more |
| `connection_gone_ends_the_input` | B3: what was received is read, then OTELNET_ERR |
| `width_follows_the_input_sent_before_it` | B3: events in stream order (lazy decoding) |
| `send_failure_is_reported` | B3: an application send that fails returns OTELNET_ERR |
| `output_is_gathered` | B3: output gathered in OTELNET_MSG_BUF (128) bytes: a message in one send, escapes not cut into tiny sends, a long stretch of data straight from the caller's buffer, a failed send leaves nothing gathered |
| `decoder_send_failure_ends` | B3: a failed automatic reply ends the connection |
| `request_failure_keeps_state` | RFC 1143; B3: a failed request leaves the Q state unchanged |
| `recv_once_per_call` | B3: recv at most once per decoding call, only when no raw byte remains |
| `pending_never_true_without_progress` | B3: pending() is true only when a call can progress |
| `handler_guard` | B3: available, read and read_into refused inside the handler |
| `end_inside_the_handler` | B3: otelnet_end() inside the handler: no further event |
| `handler_changes_take_effect_next` | B3: otelnet_use() and set_handler() inside the handler |
| `read_into_stops_before_control` | RFC 860; B3: read_into's two steps |
| `read_into_text_input` | RFC 860: with set_text_input(), read_into gives the end of line before the command after it, and drops its LF after the command |
| `use_refusals` | B3: full table, min_sb, duplicate, ONE_SHOT misuse, a missing state; the server's and the client's minimums |
| `init_starts_clean` | B3: otelnet_init() clears everything |
| `names` | B2: the lookups, IANA registry 2022-03-16, RFC 1184, RFC 2941, RFC 2946 |
| `random_streams` | B8: 400 random streams (a quarter with set_text_input()), the bounds kept, and the same digest in C and Python |
| `every_cut_payload` | B8: a message of each option cut at every length, every option on both sides (ASan) |
| `random_all_options` | B8: 300 random streams through every option, the same digest in C and Python |
| `python_values_outside_a_byte_are_refused` | Python alone (C's uint8_t can't hold them): send_sb, send_key, set_slc and forwards refuse values outside 0..255 instead of raising; map_ec_el takes bytes as C does; a short SLC table fails at construction |
| `environ_swap_is_the_old_options_alone` | RFC 1571, RFC 1572: a server's swapped VAR and VALUE apply to the old ENVIRON only, even with one state given to both |

## Tool cases: `test_otelnet_trace`

`otelnet_proxy`'s decoder (`tools/proxy/otelnet_trace.c`), the lines it prints. A tool of the
C build: there is no Python twin.

| Case | Source |
| --- | --- |
| `trace_data_lines` | RFC 854: data as a C string, a line per LF and per feed, IAC IAC as 0xFF |
| `trace_commands_and_negotiations` | RFC 854, RFC 855: commands by name, an unassigned one by number, options by their short names or numbers |
| `trace_subnegotiations` | RFC 1073, RFC 1091, RFC 1572: NAWS as its window, IS / SEND / INFO named where the option has them, other bytes as text and hex |
| `trace_elements_cut_across_feeds` | A command, a negotiation and a subnegotiation fed a byte at a time print as when fed whole |
| `trace_unfinished_elements` | A subnegotiation cut by a command, and a command, a negotiation and a subnegotiation the connection's end leaves unfinished |
| `trace_long_elements` | A subnegotiation past what is kept shows its start and its length; long data is cut into lines that fit |

## Port cases: `test_otelnet_socket`, `test_port_cpython`, `test_port_mp`

The socket port (Winsock and POSIX), the CPython port and the MicroPython port (its unix
port) run the same cases under the same names, with these exceptions: the `mp_` cases are
MicroPython's alone (the other ports use TCP keepalive, and CPython's waits may allocate),
the `cpython_` case is CPython's alone, and MicroPython runs neither the urgent-data case
(its unix port names neither MSG_OOB nor SO_OOBINLINE) nor the inheritance case (it starts no
programs).

| Case | Checks |
| --- | --- |
| `socket_data_both_ways` | B6: data both ways between the server and client roles; the negotiation over the socket |
| `socket_peer_close_ends_the_input` | B6: what the peer sent before it closed is read, then OTELNET_ERR |
| `socket_wait_pending_and_timeout` | B6: wait returns at once while pending(), and times out otherwise |
| `socket_connect_timeout` | B6: the connect timeout (TEST-NET-1, RFC 5737), a refused connect, and a timeout of 0, which only checks (fails at once) |
| `socket_write_after_peer_closed` | B6: a write after the peer closed fails with OTELNET_ERR, with no SIGPIPE |
| `socket_send_deadline` | B3, B6: a peer that never reads: the send gives up once the call has taken 5 s |
| `socket_wait_any` | B6: wait_any reports the ready ones, at once for those with pending(); a listener with a client waiting; an unused slot |
| `socket_connections_are_independent` | B6: several connections at once: each handler sees only its own events, and one ending leaves the others running |
| `socket_refuse_waiting` | B6: a single-session server turns waiting clients away, and they see the close |
| `socket_urgent_data_stays_in_the_stream` | RFC 854 (Synch); B6: IAC, then DM sent as TCP urgent data (MSG_OOB), then a data byte: the decoder takes IAC DM in its place (no warning) and the byte arrives intact (SO_OOBINLINE); the waits then time out, also with urgent data left unread out of the stream (Winsock reports it among the exceptions, which only a connect's wait looks at) |
| `socket_is_not_inherited` | B6: the listening, accepted and connected sockets are not inherited by programs the process starts (close-on-exec; not inheritable on Windows; CPython's default, PEP 446) |
| `cpython_connect_skips_an_address_it_cannot_open` | B6: CPython's connect goes on to the next address when no socket can be made for one (an unsupported family, as IPv6 where it is off), and a name that can't be one (a label over 63 characters) gives None, not an exception |
| `mp_keepalive_probes_a_silent_peer` | B6: MicroPython's NOP keepalive: after the idle time, then every interval; input starts the idle time again |
| `mp_keepalive_probe_never_waits` | B6: MicroPython's NOP probe never waits: with no room to send (a peer that doesn't read) it isn't sent, the wait returns at once, and the session goes on |
| `mp_wait_allocates_nothing` | B7: MicroPython's wait and accept allocate nothing after their first call (`micropython.heap_lock()`) |
