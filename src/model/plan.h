/* plan.h — el plan de compra: cuánto, de qué, dónde y cuándo.
 *
 * ESTO ES LO QUE EL USUARIO PIDE DE VERDAD. El resto del sistema calcula
 * percentiles, medianas sectoriales y coste fiscal; eso es el trabajo. Pero la
 * pregunta es "tengo 100 euros, ¿qué compro?", y la respuesta tiene que ser una
 * lista de órdenes ejecutables, no una tabla de candidatos ordenados.
 *
 * El problema que resuelve este módulo, que las reglas de rebalanceo no
 * resolvían: con poco dinero, repartir entre doce ideas produce doce órdenes de
 * ocho euros, y la comisión se lleva una cuarta parte de cada una. El motor
 * anterior descartaba esas órdenes una a una y devolvía una lista de buenas
 * ideas SIN NINGUNA CANTIDAD, que para el usuario es indistinguible de un
 * programa roto.
 *
 * La respuesta correcta a "tengo 100 euros" no es "no cabe nada": es
 * "concéntralo en una sola cosa, y estas son las que irían después". Así que
 * aquí primero se decide EN CUÁNTAS COSAS cabe repartir ese dinero, y sólo
 * después qué comprar.
 *
 *   posiciones_viables = dinero / (comision / coste_maximo_aceptable)
 *
 * Con 1 € de comisión y un máximo del 1%, una orden mínima sana son 100 €. Con
 * 100 € eso es UNA posición. Con 1.000 €, diez. El número sale del dinero, no
 * de una preferencia.
 *
 * El "cuándo" es la otra mitad que faltaba: si el dinero no llega para la
 * cartera objetivo, el plan dice qué comprar HOY y qué dejar para la siguiente
 * aportación, en vez de fingir que cabe todo. */
#ifndef INVEST_PLAN_H
#define INVEST_PLAN_H

#include "../data/db.h"
#include "../core/mem.h"
#include "../model/advice.h"
#include "../model/holdings.h"

#define PLAN_MAX_ORDERS 24
#define PLAN_MAX_LATER  12

typedef struct {
    char   ticker[24];
    char   name[128];
    char   market[32];        /* donde cotiza: Xetra, Nasdaq, Milan... */
    char   currency[8];
    bool   is_fund;

    double qty;               /* titulos enteros */
    Cents  price;
    Cents  amount;            /* qty * price */
    Cents  commission;
    Cents  total;             /* lo que sale de tu cuenta */
    double commission_pct;    /* comision sobre el importe: el dato que duele */

    double weight_of_plan;    /* que parte del dinero va aqui */
    double corr_portfolio;    /* correlacion con lo que YA tienes; NA si no se sabe */
    char   coverage[16];      /* que compra: evita meter dos fondos iguales */
    char   why[300];          /* por que esta y no otra */
    int    order;             /* 1, 2, 3... el orden en que ejecutarlas */
} PlanOrder;

typedef struct {
    char   ticker[24];
    char   name[128];
    char   why[240];          /* por que se queda fuera HOY */
    Cents  needed;            /* cuanto haria falta para que entrara */
} PlanLater;

typedef struct {
    Cents      cash;              /* lo que el usuario dijo tener */
    Cents      spent, commission_total, leftover;
    PlanOrder  order[PLAN_MAX_ORDERS];
    int        n_orders;
    PlanLater  later[PLAN_MAX_LATER];
    int        n_later;

    int        viable_positions;  /* en cuantas cosas cabe repartir */
    Cents      min_order;         /* orden minima sana con esta comision */
    Cents      commission_flat;
    double     max_commission_pct;

    char       headline[400];
    char       when[900];         /* cuando ejecutarlas y que hacer despues */
    char       notes[6][420];
    int        n_notes;
} PurchasePlan;

/* Construye el plan a partir de las recomendaciones ya calculadas.
 * `hr` puede ser NULL si no hay cartera. */
Err plan_build(Arena *a, Db *db, const AdviceReport *ar, const HoldingsReview *hr,
               Cents cash, PurchasePlan *out);

#endif
