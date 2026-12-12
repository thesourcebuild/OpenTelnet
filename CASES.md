# Test cases

Every case OpenTelnet's tests run, with the RFC section or rule it checks. The C library
and the Python twin run the same cases under the same names:

- **Vectors** (`tests/vectors/*.json`): byte-level cases written once as data, run by
  `tests/test_otelnet_vectors.c` (through `tests/gen_vectors.py`) and
  `tests/test_otelnet_vectors.py`.
- **Procedural cases** (`tests/test_otelnet_core.c` and `.py`): failures injected, the
  handler's rules, `read_into`, registration, the names and random streams.
- **Repository checks** (`tests/test_tables.py`, `tests/test_repository.py`): the C and
  Python tables agree entry by entry, the stubs match their modules, the versions agree,
  and this file lists every case.

`tests/test_repository.py` fails when a case is missing here.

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
| `unterminated_subnegotiation_is_given_up` | OpenLibCLI 0.8.0 |
| `subnegotiation_too_long_is_dropped` | B3 subnegotiation size |
| `command_inside_subnegotiation_ends_it` | OpenLibCLI 0.8.0 |
| `request_inside_subnegotiation_ends_it` | OpenLibCLI 0.8.0 |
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
| `send_command_refusals` | RFC 854, RFC 858 |
| `protocol_replies_are_flushed` | OpenLibCLI 0.8.0 |

## Procedural cases: `test_otelnet_core`

| Case | Checks |
| --- | --- |
| `offer_send_failure_leaves_nothing_pending` | RFC 1143; OpenLibCLI 0.8.0: a failed offer leaves nothing pending |
| `give_up_default_and_floor` | B3: give_up defaults to 1024 and is never below the buffer |
| `full_buffer_is_decoded` | B3: a full receive buffer and more |
| `connection_gone_ends_the_input` | B3: what was received is read, then OTELNET_ERR |
| `width_follows_the_input_sent_before_it` | B3: events in stream order (lazy decoding) |
| `send_failure_is_reported` | B3: an application send that fails returns OTELNET_ERR |
| `decoder_send_failure_ends` | B3: a failed automatic reply ends the connection |
| `request_failure_keeps_state` | RFC 1143; B3: a failed request leaves the Q state unchanged |
| `recv_once_per_call` | B3: recv at most once per decoding call, only when no raw byte remains |
| `pending_never_true_without_progress` | B3: pending() is true only when a call can progress |
| `handler_guard` | B3: available, read and read_into refused inside the handler |
| `end_inside_the_handler` | B3: otelnet_end() inside the handler: no further event |
| `handler_changes_take_effect_next` | B3: otelnet_use() and set_handler() inside the handler |
| `read_into_stops_before_control` | RFC 860; B3: read_into's two steps |
| `use_refusals` | B3: full table, min_sb, duplicate, ONE_SHOT misuse; the server's minimums |
| `init_starts_clean` | B3: otelnet_init() clears everything |
| `names` | B2: the lookups, IANA registry 2022-03-16, RFC 1184, RFC 2941, RFC 2946 |
| `random_streams` | B8: 400 random streams, the bounds kept, and the same digest in C and Python |
