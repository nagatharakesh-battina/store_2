/* store.c - products and orders, shared by ALL client threads.
 * One mutex (store_lock) protects everything here.
 * Rule: we only touch memory while holding the lock, and we NEVER send
 * network data while holding it (a slow client must not block the others). */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <strings.h>
#include <pthread.h>
#include "store.h"

static pthread_mutex_t store_lock = PTHREAD_MUTEX_INITIALIZER;

static Product products[MAX_PRODUCTS];
static int product_count = 0, next_product_id = 1;

static Order orders[MAX_ORDERS];
static int order_count = 0, next_order_id = 1;

/* append formatted text to a buffer */
static void app(char *out, size_t sz, const char *fmt, ...) {
    size_t len = strlen(out);
    if (len >= sz - 1) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(out + len, sz - len, fmt, ap);
    va_end(ap);
}

/* caller must already hold the lock */
static Product *find_locked(int id) {
    for (int i = 0; i < product_count; i++)
        if (products[i].active && products[i].id == id) return &products[i];
    return NULL;
}

int store_add(const char *name, int price, int stock) {
    if (price < 0 || stock < 0) return -1;
    pthread_mutex_lock(&store_lock);
    if (product_count >= MAX_PRODUCTS) { pthread_mutex_unlock(&store_lock); return -1; }
    Product *p = &products[product_count++];
    p->id = next_product_id++;
    snprintf(p->name, NAME_LEN, "%s", name);
    p->price = price;
    p->stock = stock;
    p->active = 1;
    int id = p->id;
    pthread_mutex_unlock(&store_lock);
    return id;
}

void store_init(void) {                 /* starting catalogue */
    store_add("laptop", 800, 10);
    store_add("phone", 500, 10);
    store_add("headphones", 50, 20);
    store_add("keyboard", 30, 15);
    store_add("mouse", 20, 25);
}

int store_remove(int id) {
    pthread_mutex_lock(&store_lock);
    Product *p = find_locked(id);
    if (p) p->active = 0;               /* "soft delete": old orders stay valid */
    pthread_mutex_unlock(&store_lock);
    return p ? 0 : -1;
}

int store_update(int id, int price, int stock) {
    if (price < 0 || stock < 0) return -1;
    pthread_mutex_lock(&store_lock);
    Product *p = find_locked(id);
    if (p) { p->price = price; p->stock = stock; }
    pthread_mutex_unlock(&store_lock);
    return p ? 0 : -1;
}

int store_find(int id, Product *copy) {
    pthread_mutex_lock(&store_lock);
    Product *p = find_locked(id);
    if (p) *copy = *p;
    pthread_mutex_unlock(&store_lock);
    return p ? 0 : -1;
}

void store_list(char *out, size_t sz, const char *keyword) {
    pthread_mutex_lock(&store_lock);
    int count = 0;
    for (int i = 0; i < product_count; i++)
        if (products[i].active && (!keyword || strcasestr(products[i].name, keyword))) count++;
    app(out, sz, "OK %d product(s)\n", count);
    for (int i = 0; i < product_count; i++)
        if (products[i].active && (!keyword || strcasestr(products[i].name, keyword)))
            app(out, sz, "  [%d] %-12s $%-6d stock=%d\n",
                products[i].id, products[i].name, products[i].price, products[i].stock);
    pthread_mutex_unlock(&store_lock);
}

/* Buy everything in the cart, all-or-nothing, as one atomic step. */
int store_checkout(const char *customer, CartItem *cart, int n, char *out, size_t sz) {
    pthread_mutex_lock(&store_lock);

    int total = 0;
    for (int i = 0; i < n; i++) {                       /* 1) check everything first */
        Product *p = find_locked(cart[i].id);
        if (!p) {
            app(out, sz, "ERR product %d no longer exists, nothing bought\n", cart[i].id);
            pthread_mutex_unlock(&store_lock); return -1;
        }
        if (p->stock < cart[i].qty) {
            app(out, sz, "ERR not enough stock for %s (only %d left), nothing bought\n", p->name, p->stock);
            pthread_mutex_unlock(&store_lock); return -1;
        }
        total += p->price * cart[i].qty;
    }
    if (order_count + n > MAX_ORDERS) {
        app(out, sz, "ERR order book full\n");
        pthread_mutex_unlock(&store_lock); return -1;
    }

    int oid = next_order_id++;                          /* 2) then take the stock */
    for (int i = 0; i < n; i++) {
        Product *p = find_locked(cart[i].id);
        p->stock -= cart[i].qty;
        Order *o = &orders[order_count++];
        o->order_id = oid;
        snprintf(o->customer, NAME_LEN, "%s", customer);
        snprintf(o->product, NAME_LEN, "%s", p->name);
        o->qty = cart[i].qty;
        o->total = cart[i].qty * p->price;
    }
    pthread_mutex_unlock(&store_lock);
    app(out, sz, "OK order #%d placed, total=$%d\n", oid, total);
    return 0;
}

void store_orders(char *out, size_t sz, const char *customer) {
    pthread_mutex_lock(&store_lock);
    int count = 0;
    for (int i = 0; i < order_count; i++)
        if (!customer || strcasecmp(orders[i].customer, customer) == 0) count++;
    app(out, sz, "OK %d order line(s)\n", count);
    for (int i = 0; i < order_count; i++)
        if (!customer || strcasecmp(orders[i].customer, customer) == 0)
            app(out, sz, "  ORDER #%d customer=%s item=%s qty=%d total=$%d\n",
                orders[i].order_id, orders[i].customer, orders[i].product,
                orders[i].qty, orders[i].total);
    pthread_mutex_unlock(&store_lock);
}
