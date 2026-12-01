/* handler.c - runs in its OWN THREAD, one thread per connected client.
 * Reads one command per line, does it, sends a reply that ends with a line "END". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include <unistd.h>
#include "store.h"

int active_clients = 0;

/* send a one-line reply (+ END marker) */
static void say(int fd, const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    dprintf(fd, "%s\nEND\n", buf);
}

/* send a multi-line reply (+ END marker) */
static void send_block(int fd, const char *body) { dprintf(fd, "%sEND\n", body); }

static const char *HELP_TEXT =
    "OK commands:\n"
    "  CUSTOMER:\n"
    "    NAME <your_name>            set the name used on your orders\n"
    "    LIST                        show all products\n"
    "    SEARCH <word>               find products by name\n"
    "    CART ADD <id> <qty>         put a product in your cart\n"
    "    CART SHOW | CART CLEAR      look at / empty your cart\n"
    "    CHECKOUT                    buy everything in the cart\n"
    "  ADMIN (login first):\n"
    "    LOGIN <user> <password>     LOGOUT\n"
    "    ADD <name> <price> <stock>  add a product (no spaces in name)\n"
    "    REMOVE <id>                 remove a product\n"
    "    UPDATE <id> <price> <stock> change price and stock\n"
    "    ORDERS [customer_name]      view orders\n"
    "    CLIENTS                     how many clients are connected\n"
    "  QUIT\n";

void *handle_client(void *arg) {
    int fd = *(int *)arg;
    free(arg);

    /* state that belongs to THIS client only (not shared, so no lock needed) */
    char name[NAME_LEN];
    snprintf(name, sizeof name, "guest%d", fd);
    int is_admin = 0;
    CartItem cart[MAX_CART];
    int cart_n = 0;

    char out[OUT_SIZE];
    char line[256];
    FILE *in = fdopen(fd, "r");                 /* read the socket line by line */
    if (!in) { close(fd); __sync_sub_and_fetch(&active_clients, 1); return NULL; }

    say(fd, "OK welcome to the store, you are %s. Type HELP", name);

    while (fgets(line, sizeof line, in)) {
        char cmd[32];
        if (sscanf(line, "%31s", cmd) != 1) { say(fd, "ERR empty command"); continue; }
        for (char *c = cmd; *c; c++) *c = toupper((unsigned char)*c);
        out[0] = '\0';

        if (!strcmp(cmd, "HELP")) {
            send_block(fd, HELP_TEXT);

        } else if (!strcmp(cmd, "NAME")) {
            char n[NAME_LEN];
            if (sscanf(line, "%*s %31s", n) == 1) { strcpy(name, n); say(fd, "OK hello %s", name); }
            else say(fd, "ERR usage: NAME <your_name>");

        } else if (!strcmp(cmd, "LIST")) {
            store_list(out, sizeof out, NULL);
            send_block(fd, out);

        } else if (!strcmp(cmd, "SEARCH")) {
            char word[64];
            if (sscanf(line, "%*s %63s", word) == 1) { store_list(out, sizeof out, word); send_block(fd, out); }
            else say(fd, "ERR usage: SEARCH <word>");

        } else if (!strcmp(cmd, "CART")) {
            char sub[16] = "";
            int id = 0, qty = 0;
            int got = sscanf(line, "%*s %15s %d %d", sub, &id, &qty);
            for (char *c = sub; *c; c++) *c = toupper((unsigned char)*c);

            if (got >= 3 && !strcmp(sub, "ADD")) {
                Product p;
                if (qty <= 0 || qty > 1000)       say(fd, "ERR quantity must be 1..1000");
                else if (store_find(id, &p) != 0) say(fd, "ERR no such product");
                else {
                    int i;
                    for (i = 0; i < cart_n; i++) if (cart[i].id == id) { cart[i].qty += qty; break; }
                    if (i == cart_n) {
                        if (cart_n == MAX_CART) { say(fd, "ERR cart is full"); continue; }
                        cart[cart_n].id = id; cart[cart_n].qty = qty; cart_n++;
                    }
                    say(fd, "OK added %d x %s to cart", qty, p.name);
                }
            } else if (!strcmp(sub, "SHOW")) {
                int total = 0;
                char tmp[128];
                snprintf(tmp, sizeof tmp, "OK %d item(s) in cart\n", cart_n);
                strcat(out, tmp);
                for (int i = 0; i < cart_n; i++) {
                    Product p;
                    if (store_find(cart[i].id, &p) == 0) {
                        snprintf(tmp, sizeof tmp, "  [%d] %s x%d = $%d\n", p.id, p.name, cart[i].qty, p.price * cart[i].qty);
                        total += p.price * cart[i].qty;
                    } else snprintf(tmp, sizeof tmp, "  [%d] (removed from store)\n", cart[i].id);
                    strcat(out, tmp);
                }
                snprintf(tmp, sizeof tmp, "  TOTAL $%d\n", total);
                strcat(out, tmp);
                send_block(fd, out);
            } else if (!strcmp(sub, "CLEAR")) {
                cart_n = 0; say(fd, "OK cart emptied");
            } else say(fd, "ERR usage: CART ADD <id> <qty> | CART SHOW | CART CLEAR");

        } else if (!strcmp(cmd, "CHECKOUT")) {
            if (cart_n == 0) say(fd, "ERR cart is empty");
            else {
                if (store_checkout(name, cart, cart_n, out, sizeof out) == 0) cart_n = 0;
                send_block(fd, out);
            }

        } else if (!strcmp(cmd, "LOGIN")) {
            char u[32], p[64];
            if (sscanf(line, "%*s %31s %63s", u, p) == 2 && !strcmp(u, ADMIN_USER) && !strcmp(p, ADMIN_PASS)) {
                is_admin = 1; say(fd, "OK logged in as admin");
            } else say(fd, "ERR wrong username or password");

        } else if (!strcmp(cmd, "LOGOUT")) {
            is_admin = 0; say(fd, "OK logged out");

        } else if (!strcmp(cmd, "ADD") || !strcmp(cmd, "REMOVE") || !strcmp(cmd, "UPDATE") ||
                   !strcmp(cmd, "ORDERS") || !strcmp(cmd, "CLIENTS")) {
            if (!is_admin) { say(fd, "ERR admin only, please LOGIN first"); continue; }

            if (!strcmp(cmd, "ADD")) {
                char pname[NAME_LEN]; int price, stock;
                if (sscanf(line, "%*s %31s %d %d", pname, &price, &stock) != 3) say(fd, "ERR usage: ADD <name> <price> <stock>");
                else {
                    int id = store_add(pname, price, stock);
                    if (id < 0) say(fd, "ERR could not add product");
                    else say(fd, "OK added id=%d", id);
                }
            } else if (!strcmp(cmd, "REMOVE")) {
                int id;
                if (sscanf(line, "%*s %d", &id) != 1) say(fd, "ERR usage: REMOVE <id>");
                else if (store_remove(id) == 0) say(fd, "OK removed %d", id);
                else say(fd, "ERR no such product");
            } else if (!strcmp(cmd, "UPDATE")) {
                int id, price, stock;
                if (sscanf(line, "%*s %d %d %d", &id, &price, &stock) != 3) say(fd, "ERR usage: UPDATE <id> <price> <stock>");
                else if (store_update(id, price, stock) == 0) say(fd, "OK updated %d", id);
                else say(fd, "ERR no such product or bad values");
            } else if (!strcmp(cmd, "ORDERS")) {
                char who[NAME_LEN];
                store_orders(out, sizeof out, sscanf(line, "%*s %31s", who) == 1 ? who : NULL);
                send_block(fd, out);
            } else {                                    /* CLIENTS */
                say(fd, "OK %d client(s) connected", __sync_add_and_fetch(&active_clients, 0));
            }

        } else if (!strcmp(cmd, "QUIT")) {
            say(fd, "OK bye");
            break;
        } else {
            say(fd, "ERR unknown command, type HELP");
        }
    }

    int left = __sync_sub_and_fetch(&active_clients, 1);
    printf("[server] %s disconnected (%d connected)\n", name, left);
    fflush(stdout);
    fclose(in);                                 /* also closes the socket */
    return NULL;
}
