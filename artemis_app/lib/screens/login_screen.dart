import 'package:flutter/material.dart';
import '../config/app_constants.dart';
import '../services/cognito_auth_service.dart';

/// Ekran uwierzytelniania uzytkownika w puli Amazon Cognito User Pool.
class LoginScreen extends StatefulWidget {
  /// Tworzy ekran logowania powiazany z serwisem autoryzacji [CognitoAuthService].
  const LoginScreen({
    super.key,
    required this.authService,
    required this.onLoginSuccess,
  });

  /// Serwis odpowiedzialny za uwierzytelnienie haslem i pobranie kluczy AWS STS.
  final CognitoAuthService authService;

  /// Wywolanie zwrotne uruchamiane po poprawnym zalogowaniu i zestawieniu sesji.
  final VoidCallback onLoginSuccess;

  @override
  State<LoginScreen> createState() => _LoginScreenState();
}

class _LoginScreenState extends State<LoginScreen> {
  static const double _maxFormWidth = 420.0;
  static const double _logoIconSize = 52.0;
  static const double _verticalSpacingSmall = 12.0;
  static const double _verticalSpacingMedium = 20.0;
  static const double _submitButtonHeight = 48.0;

 final GlobalKey<FormState> _formKey = GlobalKey<FormState>();
  final TextEditingController _emailController = TextEditingController();
  final TextEditingController _passwordController = TextEditingController();
  final TextEditingController _newPasswordController = TextEditingController();

  bool _isSubmitting = false;
  bool _obscurePassword = true;
  bool _obscureNewPassword = true;
  bool _isNewPasswordRequired = false;
  String? _errorMessage;

  @override
  void dispose() {
    _emailController.dispose();
    _passwordController.dispose();
    _newPasswordController.dispose();
    super.dispose();
  }

  /// Waliduje formularz i inicjuje procedure logowania SRP w Amazon Cognito.
  Future<void> _submitLogin() async {
    final FormState? currentForm = _formKey.currentState;
    if (currentForm == null || !currentForm.validate() || _isSubmitting) {
      return;
    }

    setState(() {
      _isSubmitting = true;
      _errorMessage = null;
    });

    try {
      if (_isNewPasswordRequired) {
        await widget.authService.completeNewPasswordChallenge(
          newPassword: _newPasswordController.text,
        );
      } else {
        await widget.authService.signIn(
          email: _emailController.text,
          password: _passwordController.text,
        );
      }
      if (!mounted) {
        return;
      }
      widget.onLoginSuccess();
    } on CognitoNewPasswordRequiredException catch (error) {
      if (!mounted) {
        return;
      }
      setState(() {
        _isNewPasswordRequired = true;
        _errorMessage = error.message;
      });
    } on CognitoAuthException catch (error) {
      if (!mounted) {
        return;
      }
      setState(() {
        _errorMessage = error.message;
      });
    } finally {
      if (mounted) {
        setState(() {
          _isSubmitting = false;
        });
      }
    }
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      backgroundColor: AppColors.scaffoldBackground,
      body: SafeArea(
        child: Center(
          child: SingleChildScrollView(
            padding: const EdgeInsets.all(AppDimensions.screenPadding * 2),
            child: ConstrainedBox(
              constraints: const BoxConstraints(maxWidth: _maxFormWidth),
              child: Card(
                color: AppColors.cardSurface,
                elevation: 0,
                shape: RoundedRectangleBorder(
                  borderRadius: BorderRadius.circular(AppDimensions.cardBorderRadius),
                  side: const BorderSide(
                    color: AppColors.cardBorderSubtle,
                    width: AppDimensions.cardBorderWidth,
                  ),
                ),
                child: Padding(
                  padding: const EdgeInsets.all(AppDimensions.cardPadding * 2),
                  child: Form(
                    key: _formKey,
                    child: Column(
                      mainAxisSize: MainAxisSize.min,
                      crossAxisAlignment: CrossAxisAlignment.stretch,
                      children: <Widget>[
                        const Icon(
                          Icons.shield_outlined,
                          size: _logoIconSize,
                          color: AppColors.primaryBrand,
                        ),
                        const SizedBox(height: _verticalSpacingSmall),
                        const Text(
                          'Artemis IoT',
                          textAlign: TextAlign.center,
                          style: TextStyle(
                            fontSize: 22.0,
                            fontWeight: FontWeight.w700,
                            color: AppColors.textPrimary,
                          ),
                        ),
                        const SizedBox(height: 4.0),
                        const Text(
                          'Autoryzacja AWS Cognito',
                          textAlign: TextAlign.center,
                          style: TextStyle(
                            fontSize: 13.0,
                            color: AppColors.textSecondary,
                          ),
                        ),
                        const SizedBox(height: _verticalSpacingMedium),
                        TextFormField(
                          controller: _emailController,
                          keyboardType: TextInputType.emailAddress,
                          autofillHints: const <String>[AutofillHints.username],
                          enabled: !_isSubmitting,
                          decoration: const InputDecoration(
                            labelText: 'Adres e-mail',
                            prefixIcon: Icon(Icons.email_outlined),
                            border: OutlineInputBorder(),
                          ),
                          validator: (String? value) {
                            if (value == null || value.trim().isEmpty) {
                              return 'Podaj adres e-mail uzytkownika.';
                            }
                            return null;
                          },
                        ),
                        const SizedBox(height: _verticalSpacingSmall),
                        TextFormField(
                          controller: _passwordController,
                          obscureText: _obscurePassword,
                          autofillHints: const <String>[AutofillHints.password],
                          enabled: !_isSubmitting,
                          onFieldSubmitted: (_) => _submitLogin(),
                          decoration: InputDecoration(
                            labelText: 'Haslo',
                            prefixIcon: const Icon(Icons.lock_outline),
                            border: const OutlineInputBorder(),
                            suffixIcon: IconButton(
                              onPressed: () {
                                setState(() {
                                  _obscurePassword = !_obscurePassword;
                                });
                              },
                              icon: Icon(
                                _obscurePassword
                                    ? Icons.visibility_outlined
                                    : Icons.visibility_off_outlined,
                              ),
                            ),
                          ),
                          validator: (String? value) {
                            if (value == null || value.isEmpty) {
                              return 'Wprowadz haslo.';
                            }
                            return null;
                          },
                        ),
                        if (_isNewPasswordRequired) ...<Widget>[
                          const SizedBox(height: _verticalSpacingSmall),
                          TextFormField(
                            controller: _newPasswordController,
                            obscureText: _obscureNewPassword,
                            autofillHints: const <String>[AutofillHints.newPassword],
                            enabled: !_isSubmitting,
                            onFieldSubmitted: (_) => _submitLogin(),
                            decoration: InputDecoration(
                              labelText: 'Nowe haslo docelowe',
                              helperText: 'Min. 8 znakow, duza/mala litera, cyfra i znak specjalny',
                              helperMaxLines: 2,
                              prefixIcon: const Icon(Icons.vpn_key_outlined),
                              border: const OutlineInputBorder(),
                              suffixIcon: IconButton(
                                onPressed: () {
                                  setState(() {
                                    _obscureNewPassword = !_obscureNewPassword;
                                  });
                                },
                                icon: Icon(
                                  _obscureNewPassword
                                      ? Icons.visibility_outlined
                                      : Icons.visibility_off_outlined,
                                ),
                              ),
                            ),
                            validator: (String? value) {
                              if (!_isNewPasswordRequired) {
                                return null;
                              }
                              if (value == null || value.length < 8) {
                                return 'Nowe haslo musi miec co najmniej 8 znakow.';
                              }
                              return null;
                            },
                          ),
                        ],
                        if (_errorMessage != null) ...<Widget>[
                          const SizedBox(height: _verticalSpacingSmall),
                          Container(
                            padding: const EdgeInsets.all(10.0),
                            decoration: BoxDecoration(
                              color: AppColors.statusCritical.withAlpha(20),
                              borderRadius: BorderRadius.circular(8.0),
                              border: Border.all(color: AppColors.statusCritical),
                            ),
                            child: Text(
                              _errorMessage!,
                              style: const TextStyle(
                                fontSize: 12.5,
                                color: AppColors.statusCritical,
                                fontWeight: FontWeight.w500,
                              ),
                            ),
                          ),
                        ],
                        const SizedBox(height: _verticalSpacingMedium),
                        SizedBox(
                          height: _submitButtonHeight,
                          child: FilledButton(
                            onPressed: _isSubmitting ? null : _submitLogin,
                            style: FilledButton.styleFrom(
                              backgroundColor: AppColors.primaryBrand,
                            ),
                            child: _isSubmitting
                                ? const SizedBox(
                                    width: 20.0,
                                    height: 20.0,
                                    child: CircularProgressIndicator(
                                      strokeWidth: 2.2,
                                      color: Colors.white,
                                    ),
                                  )
                                : Text(
                                    _isNewPasswordRequired
                                        ? 'Ustaw haslo i zaloguj'
                                        : 'Zaloguj do systemu',
                                  ),
                          ),
                        ),
                      ],
                    ),
                  ),
                ),
              ),
            ),
          ),
        ),
      ),
    );
  }
}