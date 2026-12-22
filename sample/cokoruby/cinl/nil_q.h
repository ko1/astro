/* Kernel#nil? and NilClass#nil? (cinls.h): the function itself is the answer */
#define KORB_CINL_OBJ_NIL_Q(X) X(OBJ_NIL_Q, korb_m_obj_nil_q, 0, { return RESULT_OK(KORB_FALSE); })
#define KORB_CINL_NIL_NIL_Q(X) X(NIL_NIL_Q, korb_m_nil_nil_q, 0, { return RESULT_OK(KORB_TRUE); })
