#ifndef _MATRICES_H
#define _MATRICES_H

// ============================================================================
// matrices.h - Transformações afins, câmera e projeções
//
// Originalmente estas funções eram implementadas à mão (exigência da disciplina
// INF01047). Agora são uma fina camada de compatibilidade sobre o GLM: a
// assinatura e o resultado numérico de cada função são os mesmos de antes
// (verificado com testes de equivalência), então o código existente não muda.
// Código novo pode usar o GLM diretamente (glm::translate, glm::quat, ...).
//
// Convenções preservadas (importante ao migrar chamadas para o GLM puro):
//   - Matrix_Translate/Scale/Rotate_* criam a matriz do zero (glm::translate(M, v)
//     multiplica sobre M).
//   - Matrix_Perspective/Matrix_Orthographic recebem near/far NEGATIVOS (z da
//     câmera, que olha para -Z), enquanto o GLM espera distâncias positivas.
//   - As projeções usam profundidade NDC em [-1, 1], como no OpenGL; o Vulkan
//     mantém essa faixa com VK_EXT_depth_clip_control (src/gfx/vulkan/pipeline.cpp).
// ============================================================================

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>

// Cria uma matriz a partir de suas LINHAS (o GLM armazena por colunas).
inline glm::mat4 Matrix(
    float m00, float m01, float m02, float m03, // LINHA 1
    float m10, float m11, float m12, float m13, // LINHA 2
    float m20, float m21, float m22, float m23, // LINHA 3
    float m30, float m31, float m32, float m33  // LINHA 4
)
{
    return glm::mat4(
        m00, m10, m20, m30, // COLUNA 1
        m01, m11, m21, m31, // COLUNA 2
        m02, m12, m22, m32, // COLUNA 3
        m03, m13, m23, m33  // COLUNA 4
    );
}

inline glm::mat4 Matrix_Identity()
{
    return glm::mat4(1.0f);
}

// T*p = p + t
inline glm::mat4 Matrix_Translate(float tx, float ty, float tz)
{
    return glm::translate(glm::mat4(1.0f), glm::vec3(tx, ty, tz));
}

// S*p = [sx*px, sy*py, sz*pz, pw]
inline glm::mat4 Matrix_Scale(float sx, float sy, float sz)
{
    return glm::scale(glm::mat4(1.0f), glm::vec3(sx, sy, sz));
}

// Rotações em torno dos eixos da base (regra da mão direita).
inline glm::mat4 Matrix_Rotate_X(float angle)
{
    return glm::rotate(glm::mat4(1.0f), angle, glm::vec3(1.0f, 0.0f, 0.0f));
}

inline glm::mat4 Matrix_Rotate_Y(float angle)
{
    return glm::rotate(glm::mat4(1.0f), angle, glm::vec3(0.0f, 1.0f, 0.0f));
}

inline glm::mat4 Matrix_Rotate_Z(float angle)
{
    return glm::rotate(glm::mat4(1.0f), angle, glm::vec3(0.0f, 0.0f, 1.0f));
}

// Norma euclidiana da parte xyz (w é ignorado).
inline float norm(glm::vec4 v)
{
    return glm::length(glm::vec3(v));
}

// Rotação em torno de um eixo arbitrário (normalizado internamente).
inline glm::mat4 Matrix_Rotate(float angle, glm::vec4 axis)
{
    return glm::rotate(glm::mat4(1.0f), angle, glm::vec3(axis));
}

// Produto vetorial da parte xyz; o resultado é um vetor (w = 0).
inline glm::vec4 crossproduct(glm::vec4 u, glm::vec4 v)
{
    return glm::vec4(glm::cross(glm::vec3(u), glm::vec3(v)), 0.0f);
}

// Produto escalar entre VETORES (w = 0). Abortar com pontos ajuda a achar bugs
// de coordenadas homogêneas, então o comportamento original foi mantido.
inline float dotproduct(glm::vec4 u, glm::vec4 v)
{
    if (u.w != 0.0f || v.w != 0.0f)
    {
        fprintf(stderr, "ERROR: Produto escalar não definido para pontos.\n");
        std::exit(EXIT_FAILURE);
    }

    return glm::dot(glm::vec3(u), glm::vec3(v));
}

// Matriz view: câmera em position_c olhando na direção view_vector.
inline glm::mat4 Matrix_Camera_View(glm::vec4 position_c, glm::vec4 view_vector, glm::vec4 up_vector)
{
    const glm::vec3 eye(position_c);
    return glm::lookAtRH(eye, eye + glm::vec3(view_vector), glm::vec3(up_vector));
}

// Projeção ortográfica. n e f são coordenadas z da câmera (negativas).
inline glm::mat4 Matrix_Orthographic(float l, float r, float b, float t, float n, float f)
{
    return glm::orthoRH_NO(l, r, b, t, -n, -f);
}

// Projeção perspectiva. n e f são coordenadas z da câmera (negativas).
inline glm::mat4 Matrix_Perspective(float field_of_view, float aspect, float n, float f)
{
    return glm::perspectiveRH_NO(field_of_view, aspect, -n, -f);
}

// ----------------------------------------------------------------------------
// Depuração: impressão de matrizes e vetores no terminal
// ----------------------------------------------------------------------------
inline void PrintMatrix(glm::mat4 M)
{
    printf("\n");
    printf("[ %+0.2f  %+0.2f  %+0.2f  %+0.2f ]\n", M[0][0], M[1][0], M[2][0], M[3][0]);
    printf("[ %+0.2f  %+0.2f  %+0.2f  %+0.2f ]\n", M[0][1], M[1][1], M[2][1], M[3][1]);
    printf("[ %+0.2f  %+0.2f  %+0.2f  %+0.2f ]\n", M[0][2], M[1][2], M[2][2], M[3][2]);
    printf("[ %+0.2f  %+0.2f  %+0.2f  %+0.2f ]\n", M[0][3], M[1][3], M[2][3], M[3][3]);
}

inline void PrintVector(glm::vec4 v)
{
    printf("\n");
    printf("[ %+0.2f ]\n", v[0]);
    printf("[ %+0.2f ]\n", v[1]);
    printf("[ %+0.2f ]\n", v[2]);
    printf("[ %+0.2f ]\n", v[3]);
}

inline void PrintMatrixVectorProduct(glm::mat4 M, glm::vec4 v)
{
    auto r = M*v;
    printf("\n");
    printf("[ %+0.2f  %+0.2f  %+0.2f  %+0.2f ][ %+0.2f ]   [ %+0.2f ]\n", M[0][0], M[1][0], M[2][0], M[3][0], v[0], r[0]);
    printf("[ %+0.2f  %+0.2f  %+0.2f  %+0.2f ][ %+0.2f ] = [ %+0.2f ]\n", M[0][1], M[1][1], M[2][1], M[3][1], v[1], r[1]);
    printf("[ %+0.2f  %+0.2f  %+0.2f  %+0.2f ][ %+0.2f ]   [ %+0.2f ]\n", M[0][2], M[1][2], M[2][2], M[3][2], v[2], r[2]);
    printf("[ %+0.2f  %+0.2f  %+0.2f  %+0.2f ][ %+0.2f ]   [ %+0.2f ]\n", M[0][3], M[1][3], M[2][3], M[3][3], v[3], r[3]);
}

inline void PrintMatrixVectorProductDivW(glm::mat4 M, glm::vec4 v)
{
    auto r = M*v;
    auto w = r[3];
    printf("\n");
    printf("[ %+0.2f  %+0.2f  %+0.2f  %+0.2f ][ %+0.2f ]   [ %+0.2f ]            [ %+0.2f ]\n", M[0][0], M[1][0], M[2][0], M[3][0], v[0], r[0], r[0]/w);
    printf("[ %+0.2f  %+0.2f  %+0.2f  %+0.2f ][ %+0.2f ] = [ %+0.2f ] =(div w)=> [ %+0.2f ]\n", M[0][1], M[1][1], M[2][1], M[3][1], v[1], r[1], r[1]/w);
    printf("[ %+0.2f  %+0.2f  %+0.2f  %+0.2f ][ %+0.2f ]   [ %+0.2f ]            [ %+0.2f ]\n", M[0][2], M[1][2], M[2][2], M[3][2], v[2], r[2], r[2]/w);
    printf("[ %+0.2f  %+0.2f  %+0.2f  %+0.2f ][ %+0.2f ]   [ %+0.2f ]            [ %+0.2f ]\n", M[0][3], M[1][3], M[2][3], M[3][3], v[3], r[3], r[3]/w);
}

#endif // _MATRICES_H
// vim: set spell spelllang=pt_br :
