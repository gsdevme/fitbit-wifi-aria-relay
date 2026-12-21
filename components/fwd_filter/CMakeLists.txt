# Decision to drop routed inbound traffic to the access point subnet (pure C).
idf_component_register(SRCS "fwd_filter.c" INCLUDE_DIRS "include" PRIV_REQUIRES subnet)
