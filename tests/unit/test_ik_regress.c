// SOURCES: qnx/plan/kin.c qnx/plan/ik.c qnx/common/matn.c qnx/common/math3d.c
/* tests/unit/test_ik_regress.c -- BUG-001: targets the solver used to miss, pinned.
 *
 * Each row is a joint vector inside the limits; its tool pose (kin_compute_tool) is the target
 * and ik_solve_pose, started from the mid-range seed, must reach it within WFS_IK_POS_TOL_M and
 * WFS_IK_ROT_TOL_RAD with every joint inside its limits. The rows come from the round-trip
 * test's generator (seeds 1 to 120 of its LCG, 1000 cases each), where the first solver (no
 * step acceptance, 32 restarts) missed them. They fall in three groups: the arm is nearly
 * singular at the answer, a joint sits within 0.05 rad of a limit, or the answer has a small
 * basin of attraction. The tolerances are never changed to make a row pass. */
#include "../../qnx/plan/ik.h"
#include "../../qnx/plan/kin.h"
#include "math3d.h"
#include "ut.h"

typedef struct {
    const char *what;
    double q[WFS_ARM_NJOINTS];
} regress_case_t;

static const regress_case_t CASES[] = {
    {"seed 3 case 461: singular (sigma_min 0.0020)",
     {-2.128856109771991, 1.6510239374741937, -2.3607920442238117, -0.46533154433892054,
      -0.13541262301003076, 3.3308366446834854, -2.1593252375418146}},
    {"seed 6 case 628: near limit (joint 6, 0.011 rad)",
     {0.23581531072198558, 0.8838821325633925, -1.6148848365997839, -3.031952757199253,
      2.6806302782853373, 3.7413980504887867, -1.7975574777701804}},
    {"seed 14 case 170: near limit (joint 6, 0.007 rad)",
     {0.15807673739749228, -1.59646782323962, -1.6971933716116359, -3.0328405929095323,
      -0.08358881393911277, -0.010730193195581023, -2.6771419104445893}},
    {"seed 28 case 281: small basin (sigma_min 0.024, nearest limit 0.08 rad)",
     {1.8679032040562196, 0.05004481540694683, -1.749647834836868, -2.827344732870223,
      2.244760349790995, 3.6719656838420116, -2.4955364704566074}},
    {"seed 30 case 395: singular (sigma_min 0.0023); near limit (joint 5, 0.040 rad)",
     {1.774600656524591, 1.435686913326545, -0.6286876538123618, -0.44805294810735186,
      -2.8574163435380813, 2.176051227862565, -0.7154896040665082}},
    {"seed 38 case 841: near limit (joint 4, 0.011 rad)",
     {0.02445945815938977, -1.631558411429341, 2.4018074637495004, -3.061165201250579,
      -1.8015690770753898, 3.116064047290975, -2.882703082199458}},
    {"seed 41 case 847: near limit (joint 6, 0.008 rad)",
     {-0.7962640092366757, -0.826776458851724, -0.7298534540477277, -2.8775236322982063,
      2.6518107504559727, 3.744891694842932, -0.23589052397526222}},
    {"seed 44 case 110: small basin (sigma_min 0.070, nearest limit 0.06 rad)",
     {0.9674420409648294, 0.6293402460743778, -1.590019030598372, -3.0112353351509222,
      2.5219738693800102, 3.6328921921263446, -2.5857990808471936}},
    {"seed 54 case 732: near limit (joint 6, 0.016 rad)",
     {0.6161507531965333, -0.9482584481409251, -2.1819695876113263, -2.90671408020675,
      2.3685149789906794, 3.7368045652397153, -1.9915142148004024}},
    {"seed 57 case 659: near limit (joint 5, 0.027 rad)",
     {-1.2440439455307113, 1.5673685868506437, -1.2911392329536275, -1.8558169398145967,
      -2.870673632999286, 2.6120640930773553, -1.9266672807633243}},
    {"seed 68 case 13: singular (sigma_min 0.0088)",
     {0.06536187504389002, 1.6290897581390453, -2.58309354335049, -0.5225694759442705,
      -0.30253744237748714, 0.7948707953932274, -2.7719830683168336}},
    {"seed 73 case 831: singular (sigma_min 0.0029)",
     {0.05886928451554363, 1.625880354276017, 2.2803517681213132, -0.4866527468759996,
      -0.062197813694406356, 0.7000711219279775, -2.726027983886284}},
    {"seed 85 case 883: small basin (sigma_min 0.132, nearest limit 0.13 rad)",
     {1.6253260498618647, 1.634190682364396, -2.3981730832438246, -2.9232932709744555,
      2.4337500941808785, 3.5333031013547016, 2.7536973292248805}},
    {"seed 99 case 160: singular (sigma_min 0.0060)",
     {2.712238143061693, 1.7014535139359532, 1.7735757497938693, -0.42705941891215504,
      -0.16641466110974656, 3.4073507877679825, -0.7799829527709576}},
    {"seed 100 case 901: near limit (joint 4, 0.023 rad)",
     {-0.055376950216716736, -1.4647353813997612, -2.6273458076049785, -3.0492121098647593,
      -2.7682535557137906, 3.605824798429168, 1.7970313471995687}},
    {"seed 102 case 952: small basin (sigma_min 0.061, nearest limit 0.09 rad)",
     {0.049747521650793214, -1.6394051831732699, 2.810651936660689, -0.8828832009304994,
      2.5834170484047756, 0.8927185291656878, -2.793526223787351}},
    {"seed 117 case 971: singular (sigma_min 0.0029); near limit (joint 7, 0.031 rad)",
     {0.17532107422976084, -1.4628882337977132, 0.9515505624186371, -0.45943808680148956,
      2.3713096011506534, 0.7718707228799377, 2.866154207255193}},
    {"seed 1 case 844: singular (sigma_min 0.0016)",
     {2.3257158189079603, 1.5792134368227977, 2.591284724194614, -0.4661180414039432,
      0.10941534243175743, 3.3527114028514684, 2.0189876517305234}},
};

int main(void) {
    double seed[WFS_ARM_NJOINTS];
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        seed[i] = 0.5 * (WFS_ARM_Q_MIN[i] + WFS_ARM_Q_MAX[i]);
    }
    int n_cases = (int)(sizeof CASES / sizeof CASES[0]);
    int ok = 0;
    for (int n = 0; n < n_cases; n++) {
        wfs_pose_t target, got;
        kin_compute_tool(CASES[n].q, &target);
        double q_out[WFS_ARM_NJOINTS];
        wfs_ik_result_t res;
        int rc = ik_solve_pose(&target, seed, q_out, &res);

        int in_limits = 1;
        for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
            in_limits = in_limits && q_out[i] >= WFS_ARM_Q_MIN[i] && q_out[i] <= WFS_ARM_Q_MAX[i];
        }
        kin_compute_tool(q_out, &got);
        double pos = math3d_dist_v3(got.p, target.p);
        double rot = math3d_angle_quat(got.q, target.q);
        int good = rc == 0 && pos <= WFS_IK_POS_TOL_M && rot <= WFS_IK_ROT_TOL_RAD && in_limits;
        if (!good) {
            fprintf(stderr, "%s: rc %d pos %.6g m rot %.6g rad after %d attempts\n", CASES[n].what,
                    rc, pos, rot, res.attempts);
        }
        CHECK_EQ_INT(rc, 0);
        CHECK(pos <= WFS_IK_POS_TOL_M);
        CHECK(rot <= WFS_IK_ROT_TOL_RAD);
        CHECK(in_limits);
        ok += good;
    }
    printf("ik regress: %d of %d formerly missed targets reached\n", ok, n_cases);
    return UT_DONE();
}
