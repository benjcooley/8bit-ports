/* Included after the unchanged game by the native and ordinary-C harnesses. */
uint8_t contract_input[2], contract_output[8];

void contract_indices(void)
{
    arcade_game.queue.write_index = contract_input[0];
    arcade_game.queue.read_index = contract_input[0];
}

void contract_queue_observe(void)
{
    uint8_t index = contract_input[0];
    contract_output[0] = arcade_game.queue.write_index;
    contract_output[1] = arcade_game.queue.read_index;
    contract_output[2] = arcade_game.event.command;
    contract_output[3] = arcade_game.event.parameter;
    contract_output[4] = arcade_game.queue.slots[index].command;
    contract_output[5] = arcade_game.queue.slots[index].parameter;
}

void contract_values(void)
{
    uint8_t volume = contract_input[1];
    arcade_game.frightened_random = (uint16_t)(contract_input[0] |
        ((uint16_t)contract_input[1] << 8));
    contract_output[0] = arcade_frightened_random_direction();
    contract_output[1] = (uint8_t)arcade_game.frightened_random;
    contract_output[2] = (uint8_t)(arcade_game.frightened_random >> 8);
    arcade_game.clock.forward = (uint8_t)(contract_input[0] ^ contract_input[1]);
    contract_output[3] = arcade_sound_envelope(contract_input[0], &volume);
    contract_output[4] = volume;
    arcade_game.dip_switches = contract_input[0];
    arcade_game.input1 = contract_input[1];
    arcade_read_dips();
    contract_output[5] = arcade_game.configured_lives;
    contract_output[6] = arcade_game.difficulty_start;
    contract_output[7] = arcade_game.cabinet;
}

void contract_boundaries(void)
{
    uint16_t i;
    uint8_t tiles = 0u, colors = 0u;
    arcade_game.game_mode = 0u;
    arcade_game.runtime_fault = 0u;
    arcade_game.level = contract_input[0];
    arcade_fruit_row();
    arcade_message(contract_input[0]);
    arcade_game.scan.next_slot = contract_input[0];
    arcade_game.scan.cadence = 0u;
    contract_output[0] = arcade_timed_next();
    contract_output[1] = arcade_game.scan.next_slot;
    contract_output[2] = arcade_game.runtime_fault;
    for (i = 0u; i < 1024u; ++i) {
        tiles = (uint8_t)(tiles + arcade_video_tiles[i]);
        colors = (uint8_t)(colors + arcade_video_colors[i]);
    }
    contract_output[3] = tiles;
    contract_output[4] = colors;
    contract_output[5] = contract_output[6] = contract_output[7] = 0u;
}
