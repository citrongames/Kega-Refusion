/* Exercise internal callback lifetime boundaries without network/account data.
 * Include the client translation unit so allocation failure can be injected only
 * into this component, without failing unrelated Qt or JSON-parser allocations. */
#include <stdlib.h>
#include <stdio.h>
static int fail_next_allocation;
static void *test_malloc(size_t size)
{
    if (fail_next_allocation) {
        fail_next_allocation = 0;
        return NULL;
    }
    return malloc(size);
}
#define malloc test_malloc
#include "../third_party/rcheevos/src/rc_client.c"
#undef malloc

static void require(int condition, const char *message)
{
    if (!condition) { fprintf(stderr, "%s\n", message); abort(); }
}

static void test_failed_callback(int scenario)
{
    rc_client_t *client = rc_client_create(NULL, NULL);
    require(client != NULL, "client allocation failed");
    rc_client_set_allow_background_memory_reads(client, 0);
    rc_client_load_state_t *load = calloc(1, sizeof(*load));
    require(load != NULL, "load allocation failed");
    load->client = client;
    load->outstanding_requests = 1;
    load->progress = RC_CLIENT_LOAD_GAME_STATE_STARTING_SESSION;
    client->state.load = load;
    rc_client_begin_async(client, &load->async_handle);

    rc_api_server_response_t response = {0};
    response.body = "{\"Success\":true}";
    response.http_status_code = 200;
    if (scenario == 0) {
        /* The response cannot be retained until the next emulation frame. */
        fail_next_allocation = 1;
    } else {
        /* An earlier request failed while this callback was still outstanding. */
        rc_client_load_error(load, RC_API_FAILURE, "earlier request failed");
        response.body = "server failure";
        response.http_status_code = 500;
    }
    response.body_length = strlen(response.body);
    if (scenario == 2)
        rc_client_fetch_game_sets_callback(&response, load);
    else
        rc_client_start_session_callback(&response, load);
    require(!fail_next_allocation, "allocation failure was not exercised");
    require(client->state.load == NULL, "failed operation remained active");
    rc_client_destroy(client);
}

int main(void)
{
    for (int scenario = 0; scenario < 3; ++scenario) test_failed_callback(scenario);
    puts("rcheevos: allocation failure and late error callbacks passed");
    return 0;
}
