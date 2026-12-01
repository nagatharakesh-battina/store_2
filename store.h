/* store.h - shared declarations for the online store */
#ifndef STORE_H
#define STORE_H

#include <stddef.h>

#define ADMIN_USER   "admin"
#define ADMIN_PASS   "admin123"

#define MAX_PRODUCTS 500
#define MAX_ORDERS   5000
#define MAX_CART     20
#define NAME_LEN     32
#define OUT_SIZE     65536          /* reply buffer per client thread */

typedef struct { int id; char name[NAME_LEN]; int price; int stock; int active; } Product;
typedef struct { int order_id; char customer[NAME_LEN]; char product[NAME_LEN]; int qty; int total; } Order;
typedef struct { int id; int qty; } CartItem;      /* one line in a customer's cart */

/* Number of clients connected right now (changed by many threads) */
extern int active_clients;

/* --- store.c : the data. Every function locks the store mutex itself --- */
void store_init(void);
int  store_add(const char *name, int price, int stock);   /* returns new id, or -1 */
int  store_remove(int id);                                 /* 0 ok, -1 not found   */
int  store_update(int id, int price, int stock);           /* 0 ok, -1 not found   */
int  store_find(int id, Product *copy);                    /* 0 ok, -1 not found   */
void store_list(char *out, size_t sz, const char *keyword);        /* keyword NULL = all */
int  store_checkout(const char *customer, CartItem *cart, int n, char *out, size_t sz);
void store_orders(char *out, size_t sz, const char *customer);     /* customer NULL = all */

/* --- handler.c : talks to one client --- */
void *handle_client(void *arg);     /* arg = malloc'd int holding the socket fd */

#endif
